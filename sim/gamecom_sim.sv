// Copyright (c) 2026 GameComXrd contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Board-level glue for the Verilator model.
//
// This module reproduces only the parts of the MiSTer `GameCom.sv` top level
// that the console core needs: the external BIOS ROM, the cartridge slots
// (a behavioural replacement for the SDRAM controller), the 8 KB NVRAM window
// and the reset/warm-boot plumbing.  The MiSTer framework (HPS IO, OSD, SD
// card, savestate manager, DDR3) is deliberately absent.
//
// Clocking: the host drives a single 10 MHz clock into both clk_sys and
// clk_vid.  The native video raster only needs clk_sys plus phi0; running the
// video domain at the pixel clock instead of the 60 MHz panel clock removes
// four fifths of the simulation events without changing the native picture.
// `video_60hz_i` must stay low in this configuration.

module gamecom_sim
(
	input  wire        clk,          // 10 MHz master clock (clk_sys == clk_vid), 2 ticks per phi0 beat
	input  wire        reset,        // core reset, active high
	input  wire        stop_disable, // skip the STOP boot screen
	input  wire        warm_boot,    // seed the warm-boot NVRAM tuple
	input  wire        video_60hz,
	input  wire [11:0] buttons,      // [0]=Up ... [11]=Power
	input  wire        touch_active,
	input  wire [3:0]  touch_x,
	input  wire [3:0]  touch_y,
	input  wire        cursor_enable,
	input  wire [3:0]  cursor_x,
	input  wire [3:0]  cursor_y,
	input  wire [64:0] rtc,
	input  wire        uart_rxd,
	input  wire        uart_cts,
	input  wire        uart_dsr,

	// ROM space is owned by the host (see core/GameComCore.cpp).  The model
	// exposes the address it wants and expects the data one clock edge later,
	// exactly like the registered RAM it replaces.
	output wire [17:0] host_bios_addr,
	output wire [20:0] host_cart_addr,  // console ROM address, unmasked
	output wire        host_cart_slot2, // 1 when slot 2 is the selected slot
	input  wire [7:0]  host_bios_q,
	input  wire [7:0]  host_cart_q,     // data of the selected slot at the (already mirrored) address
	input  wire        cart1_present,
	input  wire        cart2_present,
	// NVRAM host port.
	input  wire [12:0] nv_addr,
	input  wire [7:0]  nv_wdata,
	input  wire        nv_we,
	output wire [7:0]  nv_rdata,

	// Observability of console-side NVRAM writes (for live .sav mirroring).
	output wire        nv_core_we,
	output wire [12:0] nv_core_addr,
	output wire [7:0]  nv_core_wdata,

	// Video capture: one write strobe per visible pixel, 200x160.
	output reg         cap_we,
	output reg  [14:0] cap_addr,
	output reg  [2:0]  cap_data,
	output reg         frame_toggle,

	// Audio: unsigned 16-bit mono at phi0 (5 MHz).
	output wire [15:0] audio_pcm,

	// Development observability (not used by the frontend).
	output wire [15:0] dbg_cpu_pc,
	output wire        dbg_cpu_stopped,
	output wire        dbg_display_on,
	output wire [5:0]  dbg_cpu_state,
	output wire        dbg_cpu_halted,
	output wire        dbg_cart_read,
	output wire [7:0]  dbg_opcode,
	output wire [7:0]  dbg_ps0,
	output wire [7:0]  dbg_ps1,
	output wire [15:0] dbg_sp,
	output wire [127:0] dbg_regs,
	// Serial port pins (unused by the MVP frontend, available for later).
	output wire        uart_txd,
	output wire        uart_rts,
	output wire        uart_dtr
);

	localparam [20:0] EXT_BIOS_SIZE = 21'd262144;

	// ------------------------------------------------------------------
	// Clock enables (mirrors the MiSTer top level two-bit divider).
	// ------------------------------------------------------------------
	reg phi_div = 1'b0;
	always @(posedge clk) begin
		phi_div <= ~phi_div;
	end
	wire phi0 = (phi_div == 1'b0);
	wire phi1 = (phi_div == 1'b1);

	// ------------------------------------------------------------------
	// Console core.
	// ------------------------------------------------------------------
	wire [20:0] cart_addr;
	wire [7:0]  cart_dout;
	wire        cart_rd;
	wire        cart_wr;
	wire        cart_slot1_sel;
	wire        cart_slot2_sel;

	wire [12:0] save_addr;
	wire [7:0]  save_dout;
	wire        save_rd;
	wire        save_wren;

	wire [15:0] audio_pcm_w;
	wire        ce_pix;
	wire        hblank;
	wire        hsync;
	wire        vblank;
	wire        vsync;
	wire [2:0]  shade;

	wire [7:0]  nv_q;
	wire [7:0]  save_din;

	wire        bios_sel   = (cart_addr < EXT_BIOS_SIZE);
	wire        cart_sel   = !bios_sel;
	wire        cart_read  = cart_rd && cart_sel;

	wire        slot2_sel = cart_slot2_sel && !cart_slot1_sel;
	wire        slot_present = slot2_sel ? cart2_present : cart1_present;

	// The model samples read data a few clocks after the address phase; hold the
	// last accessed address (as the MiSTer top level does) so the registered
	// ROM output stays valid when the bus returns to idle.
	reg [17:0] bios_addr_q = 18'd0;
	reg [20:0] cart_addr_q = 21'd0;
	reg        cart_slot2_q = 1'b0;
	wire       bios_cycle = (cart_rd || cart_wr) && bios_sel;
	always @(posedge clk) begin
		if (bios_cycle) bios_addr_q <= cart_addr[17:0];
		if (cart_read) begin
			cart_addr_q  <= cart_addr;
			cart_slot2_q <= slot2_sel;
		end
	end
	assign host_bios_addr  = bios_cycle ? cart_addr[17:0] : bios_addr_q;
	assign host_cart_addr  = cart_read ? cart_addr : cart_addr_q;
	assign host_cart_slot2 = cart_read ? slot2_sel : cart_slot2_q;

	wire [7:0] cart_din = cart_read ?
		(slot_present ? host_cart_q : 8'hFF) :
		host_bios_q;
	cache_ram_dp #(
		.ADDR_WIDTH(13),
		.DATA_WIDTH(8),
		.CROSS_PORT_FORWARD(1'b1)
	) u_nvram (
		.clk_i(clk),
		.addr_a_i(nv_addr),
		.wren_a_i(nv_we),
		.wdata_a_i(nv_wdata),
		.q_a_o(nv_q),
		.addr_b_i(save_addr),
		.wren_b_i(save_wren),
		.wdata_b_i(save_dout),
		.q_b_o(save_din)
	);

	assign nv_rdata = nv_q;
	assign nv_core_we = save_wren;
	assign nv_core_addr = save_addr;
	assign nv_core_wdata = save_dout;

	GameCom #(
		.CPU_CLK_SYS_HZ(25'd10000000)
	) u_core (
		.clk_sys(clk),
		.phi0(phi0),
		.clk_vid(clk),
		.phi1(phi1),
		.reset(reset),
		.stop_disable_i(stop_disable),
		.warm_boot_i(warm_boot),
		.video_reset_i(reset),
		.cart_din_i(cart_din),
		.rom_read_ready_i(1'b1),
		.uart_rxd_i(uart_rxd),
		.uart_cts_i(uart_cts),
		.uart_dsr_i(uart_dsr),
		.buttons_i(buttons),
		.touch_active_i(touch_active),
		.touch_x_i(touch_x),
		.touch_y_i(touch_y),
		.video_60hz_i(video_60hz),
		.palette_four_color_i(1'b0),
		.cursor_enable_i(cursor_enable),
		.cursor_x_i(cursor_x),
		.cursor_y_i(cursor_y),
		.save_din_i(save_din),
		.rtc_i(rtc),
		.savestate_pause_req_i(1'b0),
		.savestate_mem_active_i(1'b0),
		.savestate_mem_type_i(3'd0),
		.savestate_mem_addr_i(25'd0),
		.savestate_mem_rd_i(1'b0),
		.savestate_mem_wr_i(1'b0),
		.savestate_mem_wdata_i(8'd0),
		.cheat_clear_i(1'b0),
		.cheat_code_i(129'd0),

		.ce_pix(ce_pix),
		.HBlank(hblank),
		.HSync(hsync),
		.VBlank(vblank),
		.VSync(vsync),
		.shade(shade),

		.cart_addr_o(cart_addr),
		.cart_dout_o(cart_dout),
		.cart_doe_o(),
		.cart_rd_o(cart_rd),
		.cart_wr_o(cart_wr),
		.cart_slot1_sel_o(cart_slot1_sel),
		.cart_slot2_sel_o(cart_slot2_sel),
		.save_addr_o(save_addr),
		.save_dout_o(save_dout),
		.save_rd_o(save_rd),
		.save_wren_o(save_wren),

		.cpu_sound_o(),
		.audio_pcm_o(audio_pcm_w),
		.cpu_txdb_o(uart_txd),
		.cpu_lcd_clk_o(),
		.cpu_doffb_o(),
		.uart_rts_o(uart_rts),
		.uart_dtr_o(uart_dtr),
		.savestate_pause_ready_o(),
		.savestate_mem_rdata_o()
	);

	assign audio_pcm = audio_pcm_w;

	assign dbg_cpu_pc = u_core.u_cpu.pc_q;
	assign dbg_cpu_stopped = u_core.cpu_stopped_w;
	assign dbg_display_on = u_core.cpu_doffb_w;
	assign dbg_cpu_state = u_core.u_cpu.state_q;
	assign dbg_cpu_halted = u_core.u_cpu.halted_q;
	assign dbg_cart_read = cart_read;
	assign dbg_opcode = u_core.u_cpu.opcode_q;
	assign dbg_ps0 = u_core.u_cpu.ps0_q;
	assign dbg_ps1 = u_core.u_cpu.ps1_q;
	assign dbg_sp = u_core.u_cpu.sp_q;
	assign dbg_regs = u_core.u_cpu.gp_shadow_flat_w;

	// ------------------------------------------------------------------
	// Visible-pixel capture.
	//
	// The video module retimes its native outputs into the clk_vid domain via
	// a one-pixel-delayed clock enable.  `ce_pix` is a combinational pulse
	// that is only visible during the edge evaluation, so register it first
	// and sample the (already registered) blanking/shade outputs one clock
	// later.  Counting only non-blanked pixels yields exactly 200x160 without
	// any cropping offset.
	// ------------------------------------------------------------------
	reg ce_pix_q = 1'b0;
	reg vblank_q = 1'b0;
	reg [8:0] cap_x = 9'd0;
	reg [8:0] cap_y = 9'd0;

	wire [14:0] cap_line_base = {6'd0, cap_y} * 15'd200;

	always @(posedge clk) begin
		ce_pix_q <= ce_pix;

		if (reset) begin
			vblank_q    <= 1'b1;
			cap_x       <= 9'd0;
			cap_y       <= 9'd0;
			cap_we      <= 1'b0;
			cap_addr    <= 15'd0;
			cap_data    <= 3'd0;
			frame_toggle <= 1'b0;
		end else begin
			cap_we <= 1'b0;

			if (ce_pix_q) begin
				if (vblank && !vblank_q) begin
					frame_toggle <= ~frame_toggle;
				end
				vblank_q <= vblank;

				if (!hblank && !vblank) begin
					cap_we   <= 1'b1;
					cap_addr <= cap_line_base + {6'd0, cap_x};
					cap_data <= shade;

					if (cap_x == 9'd199) begin
						cap_x <= 9'd0;
						cap_y <= (cap_y == 9'd159) ? 9'd0 : (cap_y + 9'd1);
					end else begin
						cap_x <= cap_x + 9'd1;
					end
				end else if (vblank) begin
					cap_x <= 9'd0;
					cap_y <= 9'd0;
				end
			end
		end
	end

endmodule

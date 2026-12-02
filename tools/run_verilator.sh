#!/bin/sh
{
  echo "=== native test ==="
  C:/Windows/System32/cmd.exe /c "echo hello-from-cmd"
  echo "cmd-exit=$?"
  echo "=== msys test ==="
  ls /clang64/bin/verilator_bin.exe
  echo "ls-exit=$?"
  echo "=== verilator ==="
  ulimit -s unlimited 2>/dev/null || true
  "$@"
  echo "v-exit=$?"
} > /c/Users/rafa_/AppData/Local/Temp/opencode/ulim.txt 2>&1

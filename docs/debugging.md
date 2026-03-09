# Debugging

## DLL logging
- File: `<WoWDir>/Logs/InputBridge.log`
- Key checkpoints:
  - DLL attach
  - UDP bind
  - Lua function registration
  - `InputBridge_NativeInit` calls
  - `InputBridge_NativePing` calls

## Common failures
- No native functions in Lua:
  - Check DLL injected from `dlls.txt`
  - Check WoW build/version and function addresses in `dll/inputbridge.c`
- No text insertion:
  - Ensure chat editbox is focused
  - Check sender sends valid `ime_commit` with non-empty `text_b64`
- No ack:
  - Verify sender target ip/port and firewall/network path

# Integration Guide

## 1) WoW side

### DLL
- Place `inputbridge.dll` into WoW root directory.
- Append `inputbridge.dll` to `dlls.txt`.

### AddOn
- Copy `addon/Interface/AddOns/InputBridge` to:
  - `Interface/AddOns/InputBridge`
- Enable addon in character selection.

### In-game commands
- `/inputbridge status`
- `/inputbridge ping`
- `/inputbridge init [ip] [port]`

## 2) Winlator-side sender (winhandler-lite)

For WoW path, send UDP `ime_commit` packets to bridge port.
Use `ime_ack` to track delivery.

Required packet:
```json
{"type":"ime_commit","seq":N,"submit":0|1,"text_b64":"..."}
```

Expected ack:
```json
{"type":"ime_ack","seq":N,"ok":0|1}
```

## 3) Validation checklist

- `InputBridge.log` shows attach + Lua function registration.
- `/inputbridge status` reports native functions available.
- Chat editbox focused: incoming `ime_commit` inserts text.
- `submit=1` sends chat message.

# wow-inputbridge

Minimal WoW input bridge focused on Chinese IME text delivery.

This project keeps only the input path needed for WoW integration:
- `dll/`: `inputbridge.dll` (x86) loaded by WoW via `dlls.txt`
- `addon/Interface/AddOns/InputBridge`: Lua addon for IME focus + text consume
- `docs/`: protocol and integration notes

Everything unrelated to input is intentionally removed.

## Repository layout

- `dll/inputbridge.c`: UDP bridge + WoW-facing native exports
- `dll/build.sh`: MinGW build script
- `addon/Interface/AddOns/InputBridge/InputBridge.lua`: in-game bridge logic
- `docs/protocol.md`: JSON wire protocol
- `docs/integration.md`: deployment/integration steps
- `docs/debugging.md`: troubleshooting notes

## Build

```bash
cd dll
./build.sh
```

Expected output:
- `dll/inputbridge.dll`

## WoW integration

1. Copy `inputbridge.dll` into WoW install directory.
2. Append `inputbridge.dll` to `dlls.txt` in WoW directory.
3. Copy addon folder:
   - `addon/Interface/AddOns/InputBridge` -> `<WoW>/Interface/AddOns/InputBridge`
4. In game:
   - `/inputbridge status`
   - `/inputbridge init 0.0.0.0 38442`

## Logging

DLL runtime log path:
- `<WoWDir>/Logs/InputBridge.log`

## License

MIT. See [LICENSE](LICENSE).

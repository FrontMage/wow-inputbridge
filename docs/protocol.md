# InputBridge UDP Protocol

## Transport
- UDP
- Default bind: `0.0.0.0:38442`

## Inbound (to DLL)

### IME commit
```json
{"type":"ime_commit","seq":123,"submit":1,"text_b64":"5L2g5aW9"}
```

Fields:
- `type`: must be `ime_commit`
- `seq`: client sequence number
- `submit`: `0` or `1`
- `text_b64`: base64-encoded UTF-8 text

## Outbound (from DLL)

### IME ack
```json
{"type":"ime_ack","seq":123,"ok":1}
```

Fields:
- `type`: `ime_ack`
- `seq`: echoes inbound `seq`
- `ok`: `1` accepted, `0` rejected

## Lua poll payload

`InputBridge_NativePollIme()` returns one pending JSON payload (string) then clears queue:
```json
{"type":"ime_commit","seq":123,"submit":1,"text_b64":"..."}
```

If empty: returns `nil`.

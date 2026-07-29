---
name: 'LiveLinkFaceDiscovery'
purpose: 'Discovers devices running the Live Link Face application on the local network via multicast UDP.'
status: 'production'
---

## Usage Notes

- `OnServersUpdated` is single-cast and the discovered set has no getter, so the delegate is the only way to read results.
- The delegate always fires on the game thread, so consumers need no additional marshalling.
- `Start()` is idempotent while running; call `Stop()` before re-binding the delegate if a consumer needs to reset the server set.
- This module only surfaces devices. Establishing a control/streaming connection to a discovered `FServer` is the responsibility of the LiveLinkFaceSource module.

## Dependencies

- Discovery transport (`FDiscoveryMessenger`) lives in `CaptureProtocolStack`; this module owns only the polling/expiry policy and the game-thread delegate, not the wire protocol.

## Adding new code

- Does it parse or format discovery packets? No — that belongs in `CaptureProtocolStack` alongside `FDiscoveryMessenger`.
- Does it establish a control connection or stream animation data? No — that belongs in the LiveLinkFaceSource module; this module stops at identifying reachable devices.
- Is it a new field on a discovered device? Add it to `FServer` only if the discovery response/notify already carries it; `FServer` mirrors the discovery payload, not the control session.
- Public/ holds only what a consumer needs to run discovery and read results (`FLiveLinkFaceDiscovery`, `FServer`); everything else stays private.

## See also

- ../LiveLinkFaceSourceEditor — sole consumer; its discovery panel populates connection fields from discovered `FServer` entries.
- ../LiveLinkFaceSource — establishes the control/streaming connection to a chosen device.
- Engine/Plugins/VirtualProduction/CaptureManager — home of `FDiscoveryMessenger` and the discovery protocol.

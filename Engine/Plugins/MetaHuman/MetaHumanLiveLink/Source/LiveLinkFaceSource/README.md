---
name: 'LiveLinkFaceSource'
purpose: 'Live Link source that connects to a Live Link Face capture device and streams its facial animation into a Live Link subject.'
status: 'production'
---

## Usage Notes

- Create the source through Live Link's source factory (the "Live Link Face" entry) or the `ULiveLinkFaceSourceBlueprint` library; both take a connection string in `ADDRESS:PORT` form. Use LiveLinkFaceDiscovery to find devices rather than hand-entering addresses.
- One source drives exactly one subject: `OnSelectRemoteSubject` always picks the first remote subject the device reports, even though the control layer and wire protocol (`SubjectId`) support several. Connecting a second device means adding a second source.
- No Live Link subject is created until the device confirms streaming has begun; nothing appears in Live Link until frames are actually flowing.
- Connecting (or reconnecting) removes the source's existing subject first, so switching device replaces the subject rather than adding another.
- Frame data is pushed from the UDP receiver thread while subject creation is marshalled to the game thread; contributors touching this path must preserve that split and keep using the `_AnyThread` Live Link client calls.

## Testing

- The module has no automated tests; it is exercised end-to-end against the Live Link Face app. Changes to packet parsing or the connection state machine need a live device (or a captured stream) to validate.

## Dependencies

- Per-frame animation preprocessing (calibration, smoothing, head-pose handling) is inherited from `UMetaHumanLiveLinkSubjectSettings` in MetaHumanLiveLinkSource; keep shared behaviour there so other MetaHuman sources benefit, and keep only face-specific settings here.
- The control and discovery transports live in `CaptureProtocolStack`/`CaptureUtils`; this module owns the Live Link integration and packet interpretation, not the wire protocol.

## Adding new code

- Adding a new per-frame data transform? It probably belongs in `UMetaHumanLiveLinkSubjectSettings::PreProcess` (MetaHumanLiveLinkSource) so it is shared, not in this module's `ProcessPacket`.
- Changing how the control/streaming session is negotiated? That is `FControlMessenger` in `CaptureProtocolStack`; this module only drives it from `FLiveLinkFaceControl`.
- Adding new public API? `Public/` holds only the source settings, the config defaults, and the Blueprint entry points; the `ILiveLinkSource` implementation, control thread, and packet parser stay in `Private/`.
- Supporting multiple subjects per device? The single-subject assumption is centralised in `OnSelectRemoteSubject`; the subject-key and static-data paths are already keyed per subject.

## See also

- ../LiveLinkFaceSourceEditor — details customization and discovery panel that drive this source from the editor.
- ../LiveLinkFaceDiscovery — locates devices to populate the connection string.
- ../MetaHumanLiveLinkSource — shared subject-settings base and preprocessing used by all MetaHuman Live Link sources.

# USDCurves - Design

Status: draft for review, 2026-12-02; time, timecode, int64 and layers revised with Mike 2026-12-03. CL 61254185 (workspace MZ_Dev-FN-44, stream //Fortnite/Dev-FN-44). It is submitted before SequencerAnimUSD (CL 60298056), which moves onto it.

## 1. Why

SequencerAnimUSD (CL 60298056) and the USD Anim Sequence work (Lucas Dower, plugin `UsdAnimSequence`, shelf 60923338) both write Unreal curves into USD. Curve assets and Verse Timeline export will too. With one mapping, DCC tools and converters need one reader, and the USD problems are fixed once. Lucas will use this plugin.

USD is editor-side source data here. Cooked builds play cooked curves (anim sequences, Verse or UObject key arrays) and never read USD.

## 2. Goals, non-goals and anti-goals

Goals:
- Curve types independent of Sequencer. Every key has its time in seconds and in whole ticks, and a curve can carry a timecode (5.4, 5.5).
- Numeric curves to and from Bezier `TsSpline`s. Bool, int, int64, enum, name and string curves to and from held time samples.
- Adapters for `FRichCurve`, `FSimpleCurve`, `FIntegralCurve`, `FNameCurve` and `FStringCurve`.
- Exact round trips: a curve read back from what the plugin wrote is identical, through `.usda` and `.usdc`.
- Other tools see the curve Unreal evaluates, under the caller's shape rules (5.6).
- Curves other tools wrote are read where they map exactly onto an Unreal curve (5.9).
- A validator for the `curve:` data.
- SequencerAnimUSD moves onto the plugin with no change to how its files evaluate, apart from the key names.

Non-goals:
- Cooked or runtime use.
- Reading the old `sequencerAnim:` keys. Only temporary test content uses them.
- Vector, colour and transform curves as one attribute. They are one curve per component.
- Curve assets and curve tables as assets. Callers pass the curve inside, for example `UCurveFloat::FloatCurve`.
- Dense per-key arrays for sampled data.
- A Python package. SequencerAnimUSD's Python mirrors the keys it reads.

Anti-goals:
- The plugin reading console variables, or depending on Sequencer or MovieScene.
- Changing a file's time base, or how existing SequencerAnimUSD curves evaluate in other tools.

## 3. Constraints

- **Plugin:** `Engine/Plugins/Runtime/USDCurves`, next to USDCore. `IsExperimentalVersion` true and `EnabledByDefault` false. Plugins that use it list it as a dependency.
- **Plugin dependency:** USDCore only. USDCore requires ControlRig, GeometryCache, HairStrands and LiveLink, so enabling USDCurves enables those too. USDCore, HairStrands and LiveLink are off by default (ControlRig and GeometryCache are on), so `EnabledByDefault` stays false.
- **Module `USDCurves`:**
  - UncookedOnly, PlatformAllowList Win64, Mac and Linux (as `UnrealUSDWrapper`), like UsdAnimSequence's Format module.
  - Public dependencies Core, CoreUObject, Engine and UnrealUSDWrapper, since the public headers take pxr types.
  - `bUseRTTI = true` and `UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this)`.
  - `bIgnoreUnresolvedSymbols` on Linux, as `USDUtilities`: the pxr headers reference CPython symbols (through `VtValue`), which resolve at load time from the interpreter the Python plugin loads. Linux links report unresolved symbols otherwise.
- **pxr code:** inside `#if USE_USD_SDK`, with pxr headers between `USDIncludesStart.h` and `USDIncludesEnd.h`. Callers hold an `FScopedUsdAllocs` scope.
- **Pure data:** the conversions take and return pxr values (`TsSpline`, `SdfTimeSampleMap`, `VtDictionary`, `VtValue`) and touch no stage and no UObject. Callers can run them in ParallelFor tasks and author serially, as SequencerAnimUSD does.
- **USD 26.03** (`PXR_VERSION 2603`). Other tools need USD 25.05 or later for splines.
- No `UE_DEPRECATED` engine API. Epic coding standards.

## 4. Approaches

- **Where it lives.** The options were modules inside SequencerAnimUSD moved later, a module in USDCore, or a new plugin. Modules in SequencerAnimUSD made sense until Lucas agreed to use the code. Mike wants a small plugin of its own rather than USDCore. **Picked: a new plugin.**
- **One plugin or two.** A second, USD-free plugin for the curve types would let code use them without USDCore, but nothing needs them without USD. **Picked: one plugin.**
- **Module type.** Runtime would build USD code into desktop cooked games for nothing. **Picked: UncookedOnly**, matching UsdAnimSequence. A Runtime module can't use the plugin.
- **Per-knot data.** Per-key arrays fit dense sampled data. Our keys are sparse, and an array indexed by key stops lining up when another tool adds or removes a knot. **Picked: knot custom data**, which moves with its knot.
- **Time.** **Picked: seconds and whole ticks for every key**, with the file's time base unchanged (5.4). Decided with Mike 2026-12-03. Rejected:
  - Time codes in seconds (timeCodesPerSecond = 1): times like k/fps aren't exact doubles, so a held sample can land on the wrong side of a key; usdview would step one second per frame; and every slope and width in existing files would change.
  - Fractional ticks for sources in seconds: no tick system keys between ticks (Sequencer, flicks, Maya), and `curve:seconds` already keeps the exact seconds.
  - Time codes in ticks for every file: UsdAnimSequence keeps its frame time codes, and its ticks still come back exactly from them.
- **Sequencer channel adapters (`USDCurvesMovieScene`).** Proposed earlier. **Left out (my call).** SequencerAnimUSD converts through its own channel model, UsdAnimSequence uses `FRichCurve`, and Timeline has its own keys, so nothing would call it. MovieScene channels also go away in UE6. Adding it later is one module.

## 5. File format

### 5.1 Curves and attributes

One curve is one attribute. The caller owns the prim, the attribute name and the schema around it.

| Curve | Attribute type | Keys |
|---|---|---|
| float | `float` | spline |
| double | `double` | spline |
| bool | `bool` | held time samples |
| int | `int` | held time samples |
| int64 (Verse `int`) | `int64` | held time samples |
| enum | `uchar` | held time samples, plus `curve:enum` when the enum is known |
| name (`FName`) | `token` | held time samples |
| string | `string` | held time samples |

- The attribute's default is the curve's default value, when it has one.
- A spline's curve type is Bezier.
- Vectors, colours and transforms are one curve per component. The caller names each one in `curve:name`, and the plugin maps no axes or units. SequencerAnimUSD uses Sequencer's channel names (`Location.X`, `Rotation.Y`, `Scale.Z`, `Color.R`); Timeline uses its own (forward, left and up, rotation in degrees). Decided with Mike 2026-12-03.

### 5.2 Custom data keys

Every key sits under `curve:`, so on disk the keys nest as `dictionary curve = { ... }`. Property names that start with `curve:` (UsdAnimSequence's `curve:value`) are a separate namespace and don't collide with them.

| Key | Where | Type | Written |
|---|---|---|---|
| `curve:version` | attribute | int | always: 1 |
| `curve:name` | attribute | string | always: the curve's Unreal name |
| `curve:defaultTangentMode` | attribute | string | on a spline with keys: its most common tangent mode |
| `curve:preInfinity` | attribute | string | pre-extrapolation, when not Constant |
| `curve:postInfinity` | attribute | string | post-extrapolation, when not Constant |
| `curve:enum` | attribute | string | on uchar curves whose enum is known: its path, for example `/Script/Engine.ERichCurveInterpMode` |
| `curve:useDefaultValueBeforeFirstKey` | attribute | bool | when true (`FIntegralCurve`) |
| `curve:timecode` | attribute | string | when the curve has a timecode (5.5) |
| `curve:timecodeRate` | attribute | string | with `curve:timecode` |
| `curve:timecodeTime` | attribute | double | with `curve:timecode` |
| `curve:slate` | attribute | string | with `curve:timecode`, when the source has a slate name |
| `curve:seconds` | attribute | double array | on a curve with keys: each key's seconds, in time order (5.4) |
| `curve:tangentMode` | knot | string | when not the default tangent mode |
| `curve:weightMode` | knot | string | when weighted |
| `curve:interpMode` | knot | string | `Linear` on a Linear key written as a curve knot (5.6), `None` on a None key |
| `curve:arriveWeight` | knot | double | when the width won't give the weight back exactly (5.7) |
| `curve:leaveWeight` | knot | double | likewise |
| `curve:arriveTangent` | knot | double | when `.usda` doesn't write the side's tangent (5.8), or the slope won't give the tangent back exactly (5.7) |
| `curve:leaveTangent` | knot | double | likewise |

Version: `curve:version` goes up only when a reader of the old version would misread a new file. A new key that old readers can ignore doesn't change it.

Reading:
- A `curve:version` newer than the reader knows is an error, and the curve isn't read.
- A curve with no `curve:version` was written by another tool, and is read as 5.9 describes. The validator warns.
- Unknown keys under `curve` are ignored, and the validator warns.
- The keys are read from the strongest layer that has a `curve` dictionary. USD merges custom data dictionaries across layers, so a weaker layer's `curve:postInfinity` would otherwise apply to a stronger layer's curve. Decided with Mike 2026-12-03.

### 5.3 Tokens

Tokens are PascalCase: the Unreal enum value names without their prefix.
- **Tangent mode:** `Auto`, `SmartAuto`, `User`, `Break`, `None`. Auto and SmartAuto are different modes.
- **Weight mode:** `None`, `Arrive`, `Leave`, `Both`.
- **Interpolation:** `Linear`, `Constant`, `Cubic`, `None`.
- **Extrapolation:** `Cycle`, `CycleWithOffset`, `Oscillate`, `Linear`, `Constant`, `None`.

### 5.4 Time

Every key has two times: its seconds, and its whole tick at the time mapping's tick resolution, like an `FQualifiedFrameTime` without a subframe. A curve can also carry a timecode (5.5). Decided with Mike 2026-12-03.

- **Sources.** Sequencer has ticks: the time mapping takes its tick resolution, and a key's seconds are its tick converted, the closest double. Timeline and anim sequences have seconds: a key's tick is its seconds at the tick resolution, 24000 by default, rounded to a whole tick. No tick system keys between ticks (Sequencer, flicks, Maya), so ticks are always whole.
- **Time codes.** seconds = (time code - TimeCodeAtSecondZero) / timeCodesPerSecond. Each file family picks its time base. SequencerAnimUSD writes timeCodesPerSecond = tick resolution and knot times in absolute ticks, so its TimeCodeAtSecondZero is 0, even though its layer's `startTimeCode` is the export start. UsdAnimSequence writes timeCodesPerSecond = frame rate and puts second 0 at its start time code.
- **Knot and sample times** are each key's tick as a time code. When timeCodesPerSecond equals the tick resolution, every time code is exactly the tick number (8000, never 7999.9999). At a frame rate it is the tick's frame time (800 ticks are one frame at 30 frames and 24000 ticks per second), which rounds back to the same tick.
- **`curve:seconds`.** A curve with keys stores each key's seconds, so seconds come back exactly even where a tick or a time code can't hold them (1.999 s at 24 time codes per second). An entry belongs to the key whose tick it rounds to. A key another tool moved or added has no entry, so its seconds come from its time code, and its tick is that rounded.
- Keys within one tick of each other are one key: the last is kept, and the others are counted (5.6).
- **Header.** `WriteTimeHeader` writes the time mapping into a layer: `timeCodesPerSecond`, `framesPerSecond` (the display rate), and a `curve` dictionary in the layer's custom data with `curve:tickResolution` and `curve:displayRate` as exact "Numerator/Denominator" strings (a double can't hold 30000/1001) and `curve:timeCodeAtSecondZero`. `ReadTimeHeader` reads it back. `startTimeCode` and `endTimeCode` stay the caller's.
- Slopes are value per time code: value per second / timeCodesPerSecond. Widths are in time codes.

### 5.5 Timecode

A timecode has one form, whatever the source: `curve:timecode`, its rate `curve:timecodeRate` ("Numerator/Denominator"), the time code it labels `curve:timecodeTime`, and the take's slate name `curve:slate` when there is one. Every curve of a source carries the same one, and a source without a timecode writes none. Decided with Mike 2026-12-03.

- **Sources:**
  - **Sequencer:** the section's `TimecodeSource` (below). Sequencer has no slate.
  - **Anim sequences from before:** the root bone's timecode attributes (`TCHour`, `TCMinute`, `TCSecond`, `TCFrame`, `TCSubframe`, `TCRate` and `TCSlate`, named in `UAnimationSettings::BoneTimecodeCustomAttributeNameSettings`), read at the first frame with `UE::Anim::TimecodeUtils::EvaluateBoneTimecodeAndSlateAttributesAtTime` on the root bone. Its `FQualifiedFrameTime` gives the timecode and rate, labelling second 0, and the slate. Attributes on other bones are ignored; in practice only the root has them.
  - **Timeline and the new anim sequences:** they keep the timecode, rate, time and slate as data, and write and read them through the plugin.
- A timecode and its rate describe a timecode that runs on from the labelled time, so a recorded stream with a jump keeps only its first-frame value. A writer that needs per-frame bone attributes back makes them from the timecode and rate.
- The timecode stays where the source put it, so it is never converted, rounded between frames, or made negative, and the curve on disk is the same whichever writer made it. `curve:timecodeTime` is the labelled time as a time code, not rounded to a tick.
- The plugin formats the string itself, never through `FTimecode::ToString`, which reads a console variable: "HH:MM:SS:FF", with ";" before the frames for drop frame. A nonzero subframe follows the frames as a decimal fraction ("01:02:03:04.5"), with the fewest significant digits (at most 9) that give the float back, however small it is. A timecode with a negative field, as `FTimecode` gives before zero, has a leading "-" and every field's absolute value ("-00:00:01:05"); a "-" anywhere else is a validation error. Decided after the builder check; the leading "-" decided with Mike after the final review.
- SequencerAnimUSD takes it from the section's `TimecodeSource`, which is the timecode at the section's start, at the sequence's display rate (MovieScene stores no rate for it). Only a section with a start frame and a timecode other than the default `FTimecode()` writes one. Sequencer's own timecode commands skip sections with no start frame too.

### 5.6 Numeric curves to splines

| Unreal | Spline |
|---|---|
| Key time, in seconds | knot time: the key's tick, as a time code; its seconds in `curve:seconds` (5.4) |
| Value | knot value, in the attribute's type |
| Constant / Linear / Cubic | next interpolation Held / Linear / Curve |
| None interpolation | Held under `bNoneInterpolationIsHeld`, else Curve, plus `curve:interpMode` = `None` |
| A Linear key followed by a Cubic key, when the shape rules make it a curve | Curve, plus `curve:interpMode` = `Linear` |
| Arrive / leave tangent, in value per second | pre / post slope, in value per time code |
| Weighted side, weight W | width = W * cos(atan(tangent per second)) * timeCodesPerSecond, shortened as the shape rules say |
| Unweighted side | width = one third of the segment, which gives the same Bezier |
| Cycle and None / CycleWithOffset / Oscillate | LoopReset / LoopRepeat / LoopOscillate |
| Linear | Sloped, at the slope the shape rules give |
| Constant, or a curve with fewer than two keys | Held |
| Default value | attribute default |

Of several keys within one tick, the last is kept and the others are counted, as SequencerAnimUSD does now.

The shape rules (`FShapeRules`) say how the caller's curves evaluate. The plugin reads no console variables.

| Rule | Sequencer | `FRichCurve` |
|---|---|---|
| `bLinearToCubicIsCurve`: a Linear key followed by a Cubic key draws a curve | `Sequencer.LinearCubicInterpolation`, on by default | false |
| `bAvoidOverlappingWeightedTangents`: overlapping weighted handles are shortened in proportion | `ControlRig.AvoidOverlappingWeightedTangents`, on by default | false |
| `bLinearExtrapolationFromEdgeKey`: Linear extrapolation follows the edge key: its tangent when Cubic, the slope to its neighbour when Linear, held when Constant | true | false: the slope through the two edge keys |
| `bNoneInterpolationIsHeld`: a key with None interpolation holds its value | true | false: `FRichCurve` evaluates it as Cubic |

The plugin provides `FShapeRules::RichCurve()`. SequencerAnimUSD builds the Sequencer rules from its console variables.

### 5.7 Exact round trips

A knot stores slope and width, where Unreal stores tangent and weight. The conversion is exact on paper but can differ in the last bit. The writer converts, checks whether the reader would get the value back identically, and writes the original into knot custom data only when it wouldn't. The check covers tangents and weights. Widths are computed from the tangents the slopes give back, as the reader computes weights from them, so a weight comes back from its width.

Identically means at the curve's value type. A Float curve's values, tangents and weights are compared as floats; a Double curve's are compared as doubles. The reader returns a Float curve's values and weights rounded to float, and its tangents unrounded: the slope times timeCodesPerSecond, or the stored tangent as the caller gave it. A float tangent comes back as the same float, and a float tangent per tick converted to seconds, as SequencerAnimUSD's are, comes back exactly. Every source today is float, so most sides come back without custom data. With timeCodesPerSecond equal to the tick resolution, as SequencerAnimUSD writes, slopes are exactly Sequencer's tangents per tick, so no tangent is stored for that reason. Decided after the builder check; unrounded tangents decided with Mike after the final review.

Two cases always store it:
- Sides whose width Ts may change when the knots are set: handles that overlap within a segment, which Ts's anti-regression shortens, and the edge handles outside every segment.
- Whether a side is weighted at all (`curve:weightMode`), since a Bezier spline has no "unweighted".

### 5.8 USD 26.03 problems the plugin owns

- **`.usda` drops tangents.** It writes a pre tangent only on the first knot or after a curve segment, and a post tangent only before one. The missing tangents go in `curve:arriveTangent` / `curve:leaveTangent`.
- **`.usdc` corrupts looping post-extrapolation.** LoopRepeat reads back as ValueBlock, LoopReset as Held, and LoopOscillate as Linear. On read and in the validator, a side's Unreal extrapolation in `curve:preInfinity` or `curve:postInfinity` wins over the spline's.
- **`.usdc` turns -0 into 0.** The round trip keeps values, not the sign of a zero.
- **`TsKnot::GetCustomDataByKey` crashes on a missing key.** The reader reads a copy of `GetCustomData()` instead.

### 5.9 Curves other tools wrote

A curve with no `curve:version` has no curve data. The reader takes what maps exactly onto an Unreal curve and rejects the rest. Decided with Mike after the builder check.

- **Read:**
  - Bezier splines. A side is weighted when its width isn't a third of its segment, within a tolerance. Edge sides outside every segment are unweighted. A key is User when its two slopes match, and Break when they differ.
  - Hermite splines, as unweighted keys, since Hermite is Bezier with every width a third.
  - Inner loops, baked into plain knots with `TsSpline::GetKnotsWithInnerLoopsBaked`.
  - `half` splines, as Float curves.
  - Float and double attributes with time samples and no spline, as most DCC exports write them: one Linear key per sample, or Constant when the stage interpolates held.
  - Extrapolation: Held as Constant, the loops as in 5.6, and Linear and Sloped as Linear. Unreal then draws its own slope beyond the edge keys, so a Sloped slope that differs is lost (my call: rejecting the curve for it would be worse).
  - Bool, int, token and string attributes as held samples, as the plugin writes them. A `uchar` reads as an Enum with no enum path.
  - The curve's name is empty, and the caller names it, for example after the attribute.
  - Time samples from value clips, as time samples.
- **Rejected,** with an `OutError` that names the feature: value blocks (in segments, extrapolation or time samples), dual-valued knots, and knots whose tangent algorithm is AutoEase. The validator reports them as errors.
- **Curves the plugin wrote get the same treatment** where another tool changed what Unreal curves can hold (BugHawk review, 2026-12-04):
  - Time samples written over the plugin's spline, in its layer or a stronger one (a bake or a cache), read as above, with the curve's name, timecode and the seconds stored for their ticks. Samples hold beyond their range, so the stored extrapolation isn't read.
  - Inner loops are baked, and value blocks, dual-valued knots and AutoEase knots are rejected, as the validator already reported.
  - A spline or samples another tool wrote in a layer stronger than the curve keys read as that tool's: `ReadCurveAttribute` leaves `curve:version` out, and the curve keeps its name and timecode.

### 5.10 Curves other tools edited

Knot custom data wins over the spline. When another tool edits a curve the plugin wrote, the reader still applies each knot's stored data, so an edit to a knot that carries a stored weight, a Linear key written as a curve knot, or a stored tangent is undone. Knots without stored data, most of them, read the edit. Decided with Mike after the builder check.

The reader can't tell a knot another tool added from the plugin's own knots without data, so it reads as unweighted, with the curve's default tangent mode. The width test of 5.9 can't be used on these curves: an unweighted side next to a weighted one isn't exactly a third wide, and the overlap rule can shorten it.

Later, the writer can add fingerprints of what it wrote: per knot, so an edited knot reads from the spline, and per curve (its knot times), so an added knot reads as 5.9 describes. Old readers ignore the new keys, so `curve:version` doesn't change.

## 6. API

Namespace `UE::USDCurves`. Names not given here are the builder's call. Everything below is inside `#if USE_USD_SDK` except the curve types.

```cpp
struct FCurveKey
{
	double Time = 0.0;              // seconds
	double Value = 0.0;
	ERichCurveInterpMode InterpMode = RCIM_Cubic;
	ERichCurveTangentMode TangentMode = RCTM_Auto;
	ERichCurveTangentWeightMode WeightMode = RCTWM_WeightedNone;
	double ArriveTangent = 0.0;     // value per second
	double LeaveTangent = 0.0;
	double ArriveWeight = 0.0;      // handle length in (seconds, value)
	double LeaveWeight = 0.0;
};

struct FCurveTimecode
{
	FTimecode Timecode;
	FFrameRate Rate;
	double Seconds = 0.0;           // the time the timecode labels
	FString Slate;                  // the take's slate name; empty for none
};

enum class ECurveValueType : uint8 { Float, Double };

struct FCurve
{
	FString Name;
	ECurveValueType ValueType = ECurveValueType::Float;
	TArray<FCurveKey> Keys;         // in time order
	ERichCurveExtrapolation PreInfinity = RCCE_Constant;
	ERichCurveExtrapolation PostInfinity = RCCE_Constant;
	TOptional<double> DefaultValue;
	TOptional<FCurveTimecode> Timecode;
};

enum class EDiscreteValueType : uint8 { Bool, Int, Int64, Enum, Name, String };

struct FDiscreteCurve
{
	FString Name;
	EDiscreteValueType ValueType = EDiscreteValueType::Int;
	TArray<double> Times;           // seconds, in time order
	// Values: one per time, of the curve's type; a TVariant or one array per type is the builder's call
	// DefaultValue: optional, of the curve's type
	ERichCurveExtrapolation PreInfinity = RCCE_Constant;
	ERichCurveExtrapolation PostInfinity = RCCE_Constant;
	FString EnumPath;               // Enum curves
	bool bUseDefaultValueBeforeFirstKey = false;
	TOptional<FCurveTimecode> Timecode;
};

/** The file's time base (5.4), as WriteTimeHeader writes it. */
struct FTimeMapping
{
	double TimeCodesPerSecond = 24.0;
	double TimeCodeAtSecondZero = 0.0;
	FFrameRate TickResolution = FFrameRate(24000, 1);   // key times are whole ticks at this rate
	FFrameRate DisplayRate = FFrameRate(30, 1);
};

/** How the caller's curves evaluate (5.6). */
struct FShapeRules
{
	bool bLinearToCubicIsCurve = false;
	bool bAvoidOverlappingWeightedTangents = false;
	bool bLinearExtrapolationFromEdgeKey = false;
	bool bNoneInterpolationIsHeld = false;

	static FShapeRules RichCurve();
};

/** What one curve attribute holds. */
struct FCurveAttributeData
{
	pxr::SdfValueTypeName ValueType;
	pxr::VtValue DefaultValue;              // empty when the curve has no default
	pxr::TsSpline Spline;                   // numeric curves
	pxr::SdfTimeSampleMap TimeSamples;      // discrete curves, and numeric curves another tool wrote as samples (5.9)
	bool bHeldTimeSamples = false;          // the stage interpolates time samples held
	pxr::VtDictionary CustomData;           // the curve keys; merged into the attribute's custom data
};

FCurveAttributeData CurveToUsd(const FCurve& Curve, const FTimeMapping& Time, const FShapeRules& Rules, int32* OutNumSkippedKeys = nullptr);
FCurveAttributeData DiscreteCurveToUsd(const FDiscreteCurve& Curve, const FTimeMapping& Time);
bool UsdToCurve(const FCurveAttributeData& Data, const FTimeMapping& Time, FCurve& OutCurve, FString& OutError);
bool UsdToDiscreteCurve(const FCurveAttributeData& Data, const FTimeMapping& Time, FDiscreteCurve& OutCurve, FString& OutError);

/** Reads what a curve attribute holds, resolved through the stage, with the stage's interpolation type. */
FCurveAttributeData ReadCurveAttribute(const pxr::UsdAttribute& Attribute);

/** A key's tick: its seconds at the tick resolution, rounded to a whole tick; and a tick's seconds, the closest double. */
FFrameNumber SecondsToTick(double Seconds, const FTimeMapping& Time);
double TickToSeconds(FFrameNumber Tick, const FTimeMapping& Time);

/** The time mapping in a layer's metadata and custom data (5.4). */
void WriteTimeHeader(const pxr::SdfLayerHandle& Layer, const FTimeMapping& Time);
bool ReadTimeHeader(const pxr::SdfLayerHandle& Layer, FTimeMapping& OutTime, FString& OutError);

/** Checks the attribute's curve keys, tokens, value types and version. */
void ValidateCurveAttribute(const pxr::UsdAttribute& Attribute, TArray<FString>& OutErrors, TArray<FString>& OutWarnings);
```

- Reading needs no shape rules. A side the rules shortened always stores its weight (5.7), and every other weight comes from its width.
- Writing an attribute clears its default, time samples and spline at the edit target first, so a curve written over another replaces it. The attribute's other custom data stays. Decided with Mike after the final review.
- Writing data without curve keys clears the attribute's curve keys at the edit target, and data of another value type writes nothing (BugHawk review, 2026-12-04).
- When the curve has no default and a weaker layer's default, spline or samples would show through, writing also authors a blocked default. It hides them, and the curve's own spline or samples in the same layer still win. Decided with Mike 2026-12-03.
- Reading an attribute takes only an authored default: a schema's fallback, such as a sphere's radius of 1, isn't the curve's default. Decided with Mike after the final review.
- Helpers that author the data on an `SdfAttributeSpecHandle` or a `UsdAttribute` are the builder's call. SequencerAnimUSD authors at the Sdf level, and UsdAnimSequence may use Usd.
- The validator checks that an enum path is well formed. Whether it names a loaded enum is the caller's check. A uchar curve without one holds plain bytes.
- **Adapters**, one pair per engine curve type: `FRichCurve` and `FSimpleCurve` to and from `FCurve`; `FIntegralCurve` (Int), `FNameCurve` (Name) and `FStringCurve` (String) to and from `FDiscreteCurve`.
  - Each engine curve's "no default" value maps to an unset default.
  - `FSimpleCurve` has one interpolation for the whole curve and no Cubic.
  - Float times and values come back exactly, since float to double is exact.
  - `FSimpleCurve` evaluates every interpolation but Constant as Linear, so its keys read as Linear or Constant. `FStringCurve` evaluates to its default before the first key, so its curve sets `bUseDefaultValueBeforeFirstKey`.
  - Writing into an `FRichCurve` or `FSimpleCurve` replaces its key handles. The integral, name and string curves keep their old keys' handles mapped, since only deleting keys drops them.
  - Times narrow to float. A key that narrows onto the previous key's time takes the next float, so keys a tick apart, as at space and constraint switches, stay apart and in order; only exactly overlapping keys are avoided.
  - `ToStringCurve` without `bUseDefaultValueBeforeFirstKey` sets the default to the first key's value, as USD holds the first sample before it.

## 7. SequencerAnimUSD on the plugin

This is revision 7 of `SequencerAnimUSD_Design.md`. It goes into CL 60298056 after this plugin.

- **Dependency:** SequencerAnimUSD lists USDCurves in its `.uplugin` and Build.cs.
- **Channel adapter:** `USDAnimSplines.h` and `.cpp` go. An adapter in SequencerAnimUSD converts `FUSDAnimChannel` (ticks, value per tick) to and from `FCurve` / `FDiscreteCurve` (seconds, value per second).
  - The time mapping is timeCodesPerSecond = tick resolution, TimeCodeAtSecondZero 0, TickResolution = tick resolution and DisplayRate = display rate, so knot times stay whole ticks. It writes the plugin's time header next to its own header, whose `displayRate` and `tickResolution` match it.
  - `FSplineSettings::FromConsoleVariables` becomes the Sequencer `FShapeRules`, with `bLinearExtrapolationFromEdgeKey` and `bNoneInterpolationIsHeld` true.
- **Keys:** the 11 custom data constants in `USDAnimSchema.h` go, and the writer, reader, validator and tests use the plugin's keys.
  - `curve:name` replaces `sequencerAnim:name` on channel attributes. The `sequencerAnim:name` schema property on prims stays.
  - Baked skeletal curves (`sequencerAnim:curves:<Curve>`) are per-frame samples, not curves of this mapping. They keep `sequencerAnim:name`.
- **Enum path:** it moves from the control prim's `sequencerAnim:enum` to `curve:enum` on its uchar channels. `sequencerAnim:enum` leaves `schema.usda` and `generatedSchema.usda`, which are regenerated as section 10.3 of that design describes.
- **Discrete channels:** control and transform channels go through the plugin too. The space channel (`sequencerAnim:space`) and the constraints' active channels keep their schema attributes and their `hasDefault` and infinity properties.
- **Timecode:** the channel, weight and time warp curves of a section carry its timecode (5.5). Import sets `TimecodeSource` on the sections it creates and leaves existing sections alone.
- **Validator:** it calls `ValidateCurveAttribute` for channel attributes, and its own check of the `sequencerAnim` custom data scope goes.
- **Python:** `schema.py`, `validate.py` and the format tests mirror the new keys.
- **Header:** `formatVersion` stays 1.0, since no file with the old keys is supported.
- **Tests:** every SequencerAnimUSD test stays green, renamed from `AI.SequencerAnimUSD` to `Plugins.SequencerAnimUSD`. The spline tests that exercise Sequencer's rules stay in SequencerAnimUSD, now going through the adapter. A test that checks which knots store a weight may need its expectation updated (risk 1).

## 8. Tests

The plugin's automation tests are named `Plugins.USDCurves.*`, as engine plugins' tests are. Decided with Mike 2026-12-03. Each case goes through `.usda` text and `.usdc` binary as well as in memory.

The C++ tests build on Windows only (`WITH_USDCURVES_TESTS`, set in `USDCurves.Build.cs`). The module needs RTTI for pxr, and with RTTI on, clang needs typeinfo for `FAutomationTestBase`, which Core, built without RTTI, never emits, so the Mac editor didn't link. MSVC emits a base's RTTI wherever it is used. Running them on Mac and Linux would take a test module without RTTI, which the pxr-typed API doesn't allow today.

- **Splines:**
  - Every interpolation, tangent mode and weight mode, with exact round trips.
  - Linear followed by Cubic under both values of `bLinearToCubicIsCurve`.
  - Overlapping weighted handles under both values of `bAvoidOverlappingWeightedTangents`.
  - Every extrapolation mode, including `.usdc` looping post-extrapolation.
  - Keys at one time.
  - Evaluation against `FRichCurve::Eval` under `FShapeRules::RichCurve()`, within a tolerance, None keys included.
  - Float curves written at timeCodesPerSecond = 30: tangents and weights come back as the same floats.
  - Float tangents per tick converted to seconds come back exactly.
  - Weighted float sides away from the edges store no weight.
- **Time:**
  - timeCodesPerSecond = tick resolution gives whole time codes.
  - timeCodesPerSecond = frame rate with a nonzero TimeCodeAtSecondZero.
  - Seconds that aren't exact in binary (1.999, 0.1, a third) come back exactly, at ticks and at 24 time codes per second, with their ticks.
  - A knot another tool moved takes its seconds from its time code.
  - The time header round trips.
  - Slopes and widths under each.
- **Discrete curves:**
  - Each value type round trips, int64 values past the int32 range included.
  - The enum path, and an enum curve without one, which writes no `curve:enum` and validates clean.
  - `bUseDefaultValueBeforeFirstKey`.
  - Extrapolation keys.
  - Defaults.
- **Timecode:**
  - Round trip with a nonzero TimeCodeAtSecondZero, labelling a time between frames.
  - Drop frame, and a nonzero subframe, down to the smallest floats.
  - A timecode before zero.
  - A slate name.
  - A curve without one writes no keys.
- **Version:** a newer version is rejected.
- **Other tools' curves (5.9):**
  - Bezier sides, weighted and not, with matching and differing slopes.
  - Hermite, inner loops and `half`.
  - Float time samples, under Linear and Held stage interpolation.
  - Linear and Sloped extrapolation.
  - Value blocks, dual-valued knots and AutoEase knots are rejected, with errors that name them.
- **Edited curves (5.10):** an edited knot with a stored weight reads the stored weight, and an added knot reads unweighted, with the default tangent mode. Time samples written over the spline read as keys with the curve's name and seconds; a dual-valued knot is rejected and an inner loop is baked.
- **Validation:** bad tokens, wrong value types, a missing enum path, unknown keys, and a bad timecode or rate. A curve the plugin wrote with CycleWithOffset post-extrapolation is clean through `.usdc`.
- **Attributes:** a curve written over another replaces it, and a schema's fallback isn't read as a default. A curve written in a stronger layer reads back as written, whatever a weaker layer holds. Time samples in a stronger layer over a curve the plugin wrote, and value clips, read as keys. Data without curve keys clears them, and data of another value type writes nothing.
- **Adapters:** each engine curve type round trips through USD. `FSimpleCurve` None reads as Linear, writing into a curve replaces its key handles and sorts its keys, and an `FStringCurve` uses its default before the first key.

## 9. Left to the builder

- File layout inside the module, and helper names.
- How the tick snap computes exact time codes.
- How timecode strings and rates are parsed, and how many subframe digits give the float back.
- The form of `FDiscreteCurve`'s values and default.
- The tolerances for a third of a segment and for matching slopes (5.9).
- Authoring helpers (section 6).

## 10. Risks

1. **Width math.** Today's code mirrors Sequencer's float time factors (`FWeightedCubicInterpolation`). The plugin computes in double seconds, so widths can differ in the last bit. Round trips stay exact through 5.7, but SequencerAnimUSD tests that check which knots store a weight may change. Spline evaluation in other tools differs by far less than any test tolerance.
2. **Lucas's agent copied the old code.** It must move to the new names and this API, including the 2026-12-03 time changes (`curve:seconds`, the time header, `FTimeMapping`). Mike tells Lucas.
3. **Sequencer's timecode rate** is assumed to be the display rate (5.5).
4. **Removing `sequencerAnim:enum`** means regenerating SequencerAnimUSD's schema files.
5. **USDCore's dependencies** (ControlRig, GeometryCache, HairStrands, LiveLink) come with the plugin, in editor and uncooked builds.
6. **Edits in other tools** to knots that carry stored data are undone on read, and added knots lose their handle lengths, until fingerprints are added (5.10).

# Dynamic Force-Driven Wind

A practical guide to how DynamicWind's force-based mode actually works and what
levers you have to make foliage feel right.

> **Mode switch:** `DynamicWind.Mode 1` (default). `0` evaluates the legacy
> parametric/cardinal rotation as the base pose. The integrator still runs and
> per-instance forces and push capsules still contribute; force mode changes the
> base rotation composition. Everything in this guide assumes mode `1`.

---

## 1. The big picture in five sentences

For every bone of every wind-driven instance, every frame:

1. The system computes a **torque** from three sources: global aerodynamic
   drag, per-instance force volumes (`UDynamicWindForceComponent`), and push
   capsules.
2. That torque feeds **two oscillators per bone**: a low-frequency *sway* and
   a high-frequency *flutter*.
3. Sway is an underdamped spring driven by drag — slow body movement.
4. Flutter is a critically-damped spring driven by **vortex-shedding lift** —
   the shimmer/buffeting layer that grows with wind speed.
5. Both bends are summed into a single rotation per bone — that rotation
   **is** the bone's local rotation in force mode — and then composed up the
   skeleton by the FK pass.

That's it. The rest of this doc is *which knobs change what part of that
pipeline*.

---

## 2. What's auto-computed from the mesh (you don't tune these)

When you assign a `UDynamicWindSkeletalData` asset to a SkeletalMesh, the
`DynamicWindMeshAnalyzer` derives per-bone physical quantities offline (cached
in DDC). This bake runs once per mesh edit; if it hasn't completed yet the
bones hold bind pose without forces.

| Field | Source | Meaning |
|---|---|---|
| `Mass` | wood volume × `Density`, plus leaf area × `LeafArealDensity` | kg per bone cluster |
| `InertiaAboutCenterOfMass` | geometry-derived inertia; uniform-rod approximation may be used for fallback geometry | bending inertia |
| `DragArea` | surface area × `SurfaceToProjectedAreaScale` | m² catching wind |
| `CenterOfMass` / `CenterOfPressure` | geometric centroids | lever arm origins |
| `Subtree*` | bottom-up compounding | **every** resolved bone uses its full outboard subtree for drag, CoP, and inertia; serialized incremental/self fields are analysis data, not the active provider source |
| `LongestPathArcLength` | longest path through the bone, **within its simulation group** | the real branch length that drives the sway length/frequency law and converts the `MaxBend` budget into a curvature |
| Nanite assembly geometry | assembly parts folded in per node, classified per material section | a section that encloses a volume is folded in as wood (volume × `Density`); everything else as thin sheets (area × `LeafArealDensity`). Disable per-asset with `bIncludeAssemblyGeometry` or globally with `DynamicWind.Bake.IncludeAssemblyGeometry` |
| `CrossSectionRadius` | base-mesh volume only: `sqrt(V / (pi * L))` | structural width per joint, used by the debug rings. Assembly geometry excluded |

**Implication for you:** the same authored frequency on a small bush and a
hero tree won't look the same in motion — the *mesh* determines mass, inertia,
and drag area. Authoring frequency, max bend, and settling time are observable
controls; the system back-solves spring stiffness and damping coefficient from
each bone's actual baked inertia so the *visible* behavior matches what you
authored.

**Required for the bake:** the mesh must keep its source `FMeshDescription`
(bulk data preserved on import) and have skin weights. If the bake errors out,
the bones go zero-stiffness / zero-drag — the asset will look stuck in bind
pose.

---

## 3. Structuring the skeleton — bone chains and segment length

Everything in this guide tunes a skeleton you've *already rigged*. A few structural
choices upstream of tuning decide whether the knobs behave predictably. Short
version: **use enough segments to resolve the bend you want, and avoid
sub-centimetre segments.**

The solver's state is a *curvature* applied over each bone's own segment length, so
a chain's total bend is ~invariant to how finely it is boned — and both the
`MaxBend` budget and the sway length/frequency law key off **branch path length**,
not segment length. What is genuinely length-sensitive is 3.1 (taper is indexed by
bone count) and 3.2 (a bone is the unit of bend resolution).

Uniform segment length is **not** a solver-stability requirement. Each bone's
stiffness and damping are back-solved from that bone's *own* baked inertia to hit
the frequency you author (`k = (2πf)²·I`, `c = 2ζ·√(k·I)` in
`DynamicWindProvider.cpp`), so raw length/inertia is largely compensated on the
frequency axis — a long, heavy bone just gets proportionally more stiffness.
Uniform lengths matter for the two reasons below.

### 3.1 Taper is indexed by bone count, not arc length

Every Base→Tip taper (`Frequency`, `SettlingTime`, `MaxBend`, `Influence`, and
the `TipFalloffPower` curve over them) is applied along a **chain ratio** that is
purely topological:

```
ChainRatio = IndexInBoneChain / (NumBones − 1)
```

It counts bones, not centimeters. If one segment eats half the chain's arc but is
1 of 8 bones, it sits at ratio `≈0.14` — so the taper you authored lands at the
wrong *physical* place along the branch. Uniform segment lengths make chain ratio
track real distance, so the taper reads where you drew it.

> **Trunks differ:** trunk taper uses world height (`Z / SkeletonHeight`), not
> chain ratio, so trunk segment *count* matters less for taper — but 3.2 and 3.3
> still apply to trunks.

### 3.2 A bone is the unit of bend resolution

Bending happens only at joints; each segment is a rigid facet.

- **Overly long bones** → coarse, angular silhouette. The chain can't form a
  smooth arc because there are too few hinges — a hero branch that should curve
  reads like a folding ruler. Add segments where you need the bend to be smooth.
- **Overly short bones** → wasted resolution and possible degeneracy. In the
  derivation, bone length is floored at 1 cm and inertia at a tiny epsilon;
  sub-centimeter segments can hit those floors and read as twitchy or jittery.

Rule of thumb: pick a segment length that matches the *bending detail* you need,
then hold it consistent down the chain.

### 3.3 Branch sway frequency scales with the branch's physical length

Branch **sway** frequency (not flutter) carries a length term against a fixed 1 m
reference:

```
TargetFreqHz *= pow(Branch.LengthReference / BranchPathLength, LengthFrequencyVariation)
```

`BranchPathLength` is the arc length of the longest path through that bone measured
**within its own simulation group** — a real branch length, not the bone's own
segment. Re-boning a chain more finely does not change it.

This applies to the **CVar default** frequency, not to an authored one: a group that
overrides *both* `BaseFrequency` and `TipFrequency` is used verbatim and skips the
gradient entirely. Overriding only one endpoint does **not** skip it.

Trunks have the same term against their own height, with its own default (`0.8`) and
reference. With `LengthFrequencyVariation > 0` (branch default `0.5`), **shorter branches sway
faster**, which is the correct cantilever behaviour and what stops short branches
looking rubbery (amplitude falls as 1/f²). `0` disables the term and makes every
branch sway at the raw default regardless of length. `1.0` is the physically
correct exponent but drives the shortest branches high enough to alias, so the
result is bounded by `Branch.LengthFrequencyMin` / `Max` (default 0.5–6 Hz).

This keys off branch length, so **segment length does not affect it** — grading
segment lengths within a chain does not change sway speed.

### 3.4 Checklist

- Uniform segment length within each chain.
- Comparable lengths across sibling chains at the same tier.
- Enough segments per chain to resolve the bend you want (smooth arc = more hinges).
- No sub-centimeter segments.

| Symptom | Likely structural cause |
|---|---|
| Taper "bunches" — Base values persist too far or Tip hits too early, regardless of `TipFalloffPower` | Uneven segment lengths: chain ratio (bone count) doesn't match arc length. |
| Branch bends in visible straight facets, won't form a smooth arc | Too few / too-long segments — not enough hinges. |
| A short branch sways much faster than its neighbours | `LengthFrequencyVariation` acting on a genuinely short *branch* (not segment). Evening out segment lengths will not change this — lower the exponent or set it to `0`. |
| Bone reads jittery / over-twitchy at rest | Sub-centimeter segment hitting the length/inertia clamp floors. |

---

## 4. Who tunes what — four tiers

DynamicWind's tuning surface splits by *who owns what*. Most tech artists work
in **Tier 3 (per-asset)**. Tier 1 is set once during project setup and shouldn't
be touched per asset; Tier 2 is driven by gameplay/weather state, not tuned
directly; Tier 4 is gameplay-event placement.

| Tier | Scope | Examples | Who owns it |
|---|---|---|---|
| **1. Project setup** | Calibrates the physics baseline across **all** foliage in the project. Set once. | `InertiaScale` defaults, flutter wind ramp | TA lead / rendering engineer |
| **2. Runtime wind feed** | World wind state supplied each frame by gameplay/weather. | `WindDirection`, `WindSpeed`, `WindAmplitude`, `WindTexture` | Wind manager / weather logic |
| **3. Per-asset** | This particular tree/bush/grass — how it responds vs. the project baseline. **The main TA tuning surface.** | Simulation-group physics fields, `bIsEnabled`, `MaxActiveInstances` | Asset TA |
| **4. Per-instance gameplay** | Localized events. Spawned by gameplay. | Force volumes, push capsules | Gameplay / level designers |

Tier 5 — **the mesh** — gets you mass, drag area, inertia, CoP, and the shedding
coefficient via the auto-bake (see [§2](#2-whats-auto-computed-from-the-mesh-you-dont-tune-these)).
No knobs there for you.

The resolution order for any per-bone physics value is: **per-group override (if
`bOverride*` is checked) → the matching `DynamicWind.Default.Trunk.*` or
`…Default.Branch.*` CVar** (Tier 1). Whether the trunk or branch CVar applies is
decided by the group's `bIsTrunkGroup` flag.

---

## 5. Tier 1 — Project-level wind tuning

**Set these once when you spin up the project.** They define the physical
baseline of foliage in your world — the modal inertia correction and how
flutter ramps with wind speed. Per-asset overrides exist for some of them, but
you should almost never need them — if a single asset feels wrong, prefer
tuning that asset's sway frequency or `WindResponseScale` first.

### 5.1 Modal inertia scale

A modal correction applied to the analyzer's rigid-body inertia so a bone
responds like a continuous bending beam rather than a stiff rod. Tune once so
foliage doesn't feel "twitchy" (scale too low) or "syrupy" (scale too high) at
the same authored sway frequency.

| CVar | Default | Notes |
|---|---|---|
| `DynamicWind.Default.Trunk.InertiaScale` | `1.0` | No correction by default. Raise it if trunks feel twitchy for their size — a bigger correction. |
| `DynamicWind.Default.Branch.InertiaScale` | `1.0` | Branches are shorter, closer to a stiff rod — no correction by default. |

**What it actually does:** stiffness is derived as `k = (2πf)²·I`, so raising
`InertiaScale` raises `I` *and* `k` together. Frequency is unchanged (it cancels),
but amplitude is `τ/k`, so **bend is inversely proportional to `InertiaScale`** —
it is effectively an amplitude divider.

Both groups now default to `1.0`, i.e. **no modal correction unless you ask for it**.
Raise it to damp a group that feels twitchy for its size; drop below `1.0` to amplify.
When a trunk won't bend far enough this is still the highest-leverage knob, because
raising `MaxBend` does nothing to a trunk that is nowhere near its clamp.

### 5.2 Flutter wind ramp

Flutter intensity and frequency ramp with wind speed. These six values define the ramp.
Set once per project so storms shimmer consistently across all foliage.

| Field (on `FDynamicWindParameters`) | Default | Notes |
|---|---|---|
| `FlutterWindRampStart` (m/s) | `0.0` | Wind speed at the bottom of the ramp. |
| `FlutterWindRampEnd` (m/s) | `20.0` | Wind speed at the top of the ramp. Pick your project's "storm" wind speed. |
| `FlutterFrequencyScaleStart` | `0.5` | Flutter frequency multiplier at/below the wind-ramp start. |
| `FlutterFrequencyScaleEnd` | `1.0` | Flutter frequency multiplier at/above the wind-ramp end. |
| `FlutterAmplitudeScaleStart` | `1.0` | Calm-wind shimmer baseline. The always-on flutter intensity floor. |
| `FlutterAmplitudeScaleEnd` | `1.0` | **Main storm-shimmer dial.** Bump above `Start` until heavy wind shimmer reads. |

**Simple recipe:** set `FlutterWindRampEnd` to your project's storm wind speed
(typically 15–25 m/s). Leave `FlutterAmplitudeScaleStart` at `1.0`. Tune
`FlutterAmplitudeScaleEnd` upward (typical: `1.5–3.0`) until storms shimmer
hard enough to read.

### 5.3 Misc project CVars

| CVar | Default | Notes |
|---|---|---|
| `DynamicWind.Mode` | `1` | `1`=force-based (this guide). `0`=stylized wind (legacy canned animation). |
| `DynamicWind.SpeedRateOfChange` | `10.0` | Slew rate (m/s per second) on wind **speed** changes - prevents pops. Applies to speed fed through the parameters struct as well as the override. Crosses the full 0-20 m/s range in ~2 s. |
| `DynamicWind.AmplitudeRateOfChange` | `0.5` | Same for **amplitude**. Separate knob because the units differ - amplitude is a ~0-1 multiplier, so the default crosses its full range in ~2 s. |
| `DynamicWind.MaxActiveInstances` | `256` | Default per-mesh per-instance track budget when the asset doesn't set its own. |
| `DynamicWind.DemoteGracePeriod` (s) | `3.0` | How long an inactive per-instance track lingers before demoting. Tune up to avoid pop, down to reduce slot pressure. |
| `DynamicWind.PreferAsyncCompute` | `false` | Perf knob — run on async compute if supported. |
| `DynamicWind.Cull.UseDeformingHint` | `1` | Perf knob — skip simulation for Nanite instances no view is animating. |

---

## 6. Tier 2 — Runtime wind feed (`FDynamicWindParameters`)

The world's wind state, in motion — wired up by whatever runs your wind in-game
(a wind manager or transform-provider plumbing). Driven by gameplay/weather;
not "tuned" in the static sense.

### 6.1 Wind speed reference

| Wind speed | Feel | Notes |
|---|---|---|
| `3 m/s`  | Light breeze | Leaves rustle. |
| `5 m/s`  | Default | Visible sway. |
| `10 m/s` | Stiff breeze | ~4× the push of 5 m/s — force scales with wind speed *squared*. |
| `20 m/s` | Storm | Dramatic bending. |
| `30+ m/s` | Gale | ~75 mph; engine caps around here. |

### 6.2 The fields

| Field | What it does |
|---|---|
| `WindDirection` | World-space direction wind blows TOWARD. |
| `WindSpeed` (m/s) | The actual wind speed. Driven by weather/storms. Drives aerodynamic pressure everywhere. |
| `WindTexture` | 2D noise sampled for spatial turbulence variation. Without it, drag noise is purely temporal. |

### 6.3 `WindAmplitude` — depends on your project

This one's worth its own callout because the right usage depends on scene style.

- **Physically-based scenes:** treat `WindAmplitude` as a *calibration constant*.
  Set once and leave it. Modulate `WindSpeed` for storms instead so force
  scaling stays physically consistent — a 2× wind speed is a 4× push, which is
  what you want.
- **Stylized scenes:** OK to modulate `WindAmplitude` dynamically. It's a global
  multiplier on applied torque (sway *and* flutter together) — the global
  intensity knob. Useful for fading wind in/out for indoor scenes, dramatic
  beats, or designer-driven storm flares.

---

## 7. Tier 3 — Per-asset tuning

### 7.1 Asset top level (`UDynamicWindSkeletalData`)

Open the asset (it lives as `AssetUserData` on the SkeletalMesh).

| Field | Meaning |
|---|---|
| `bIsEnabled` | Gates the mesh-physics bake. Off = no mass/drag/inertia data, integrator emits zero-stiffness/zero-drag and the bone holds bind pose under any force. Effectively a master switch even in force mode. |
| `MaxActiveInstances` / `bOverrideMaxActiveInstances` | Cap on simultaneously-active per-instance integrator tracks for this mesh. When exceeded, extra instances fall back to the shared cardinal pool. Tune **up** when every visible copy needs its own response to nearby forces (hero foliage at low draw counts); tune **down** to save GPU budget on assets where shared animation is good enough (dense scatter like grass, weeds). |
| `SimulationGroups` | The actual tuning surface — see below. |
| `Density` (kg/m³) | Bulk density used to turn wood volume into mass. Softwood (spruce, pine) ~450–550; hardwood ~700–900. Default `700`. **Changing this re-bakes.** |
| `LeafArealDensity` (kg/m²) | Leaf mass per unit surface area, for geometry that encloses no volume. Default `0.6`. **Changing this re-bakes.** |
| `bIncludeAssemblyGeometry` | Whether Nanite assembly parts contribute mass, drag and area at all. |

#### Density and LeafArealDensity

These are the only knobs that change what the *bake* produces, so they are the lever
for "this asset is too heavy / too floppy" problems that no amount of frequency tuning
fixes. Both feed the derived data key, so editing either forces a re-bake.

Neither changes how **fast** anything oscillates. Stiffness is derived from the target
frequency and the baked inertia, so raising `Density` raises mass and inertia together
and the sway rate stays put — what moves is how far a bone deflects under the same
wind, and how much its subtree loads the joints above it.

`LeafArealDensity` is the one to reach for on dense canopies. Leaf mass dominates
branch-tip inertia, so lowering it is what makes tips lively again; raising it settles
a canopy that flails. It is clamped above zero — zero leaf mass on card geometry gives
the massless-sail behaviour the wood/leaf split exists to prevent.

> **Ordering:** re-bake before you judge any frequency or amplitude work. Mass feeds
> inertia, which feeds the stiffness solve, so numbers measured before a density change
> do not carry over.

> **Cardinal-rotation-only fields:** `bIsGroundCover` and `GustAttenuation`
> affect the legacy parametric/cardinal rotation used by `DynamicWind.Mode 0`.
> They do not alter the force-mode integrator path.

### 7.2 Simulation Groups (`FDynamicWindSimulationGroupData`)

A simulation group is a labeled set of bones (e.g. "trunk", "low_branches",
"leaves") that share physics parameters. **This is where you'll spend most of
your tuning time.** Every parameter below tapers **Base → Tip** along the chain
via `TipFalloffPower`. Set Base = Tip for uniform behavior.

For Base&rarr;Tip tapers, defaults shown as `Base → Tip` (or a single number
when Base = Tip, i.e. no taper).

| Field | Branch default | Trunk default | What it controls |
|---|---|---|---|
| `bIsTrunkGroup` | `false` | `true` | Switches taper basis (chain ratio for branches; Z/SkeletonHeight for trunks) and which CVar defaults apply. **Set this first.** |
| `Base/TipFrequency` (Hz) | `3.0 → 4.0` | `5.0 → 7.0` | Natural sway frequency **before** the length gradient divides it down. Tip &gt; Base = whippier ends. Override **both** to bypass the gradient. |
| `Base/TipSettlingTime` (s) | `3.0 → 2.0` | `4.0 → 2.0` | Time for an impulse to decay to ~5%. Lower = snappier; higher = more ringing. |
| `Base/TipMaxBend` (rad chain budget) | `2.0` | `0 → 1.5` | **Total bend budget for the whole chain, in radians end to end** (1.57 = 90°) — not a per-joint angle. Runtime divides it by the group path length to produce the per-bone curvature limit (radians per metre). Applies to trunk and branch groups alike. `0` = rigid. Sway and flutter are clamped against the resulting runtime limit. |
| `TipFalloffPower` | group property `1.5`; CVar fallback `1.0` | group property `1.5`; CVar fallback `1.0` | Power curve on every Base→Tip lerp. **Counterintuitive name:** `>1` makes the *Base* value dominate more of the chain (longer rooted section, late transition near the tip); `<1` transitions to Tip values earlier. `1.0` is a straight linear ramp. |
| `LengthFrequencyVariation` | `0.5` | `0.8` | `>0` makes shorter structures sway faster (see 3.3) — keyed on group-scoped path length for branches and on tree height for trunks, never on segment length. `0` disables it, which leaves the un-divided defaults in force and reads far too fast; lower them to match. Skipped when the group authors **both** frequency endpoints. |
| `FlutterFrequency` | `1.0` | `1.0` | Multiplier on per-bone natural frequency for the flutter oscillator. `>1` = fast shimmer above sway; `<1` = slower buffet. Combines with the project-level flutter ramp (Tier 1). |
| `bUseHardBendClamp` | `true` | `true` | Hard-project bend to `MaxBend` every step. Disabling enables a **soft clamp — only use on trunks.** Soft clamping bleeds energy out of the motion, which reads as desirable subtle damping on a trunk but wrong on branches/leaves. **Rigid bones (`MaxBend < 0.01`) always hard-clamp** regardless. |
| `WindResponseScale` | `1.0` | `1.0` | **Per-asset intensity knob.** Scales `DragArea` for this group (sway AND flutter together). The asset-level counterpart to global `WindAmplitude` — use to dial individual foliage assets up or down vs. the project baseline. |
| `Influence` / `bUseDualInfluence` / `MinInfluence` / `MaxInfluence` / `ShiftTop` | varies | varies | Single influence or dual-influence ramp along the chain (per-bone wind weight). |

> **`InertiaScale` lives on the group too but is set globally** at Tier 1 via
> `DynamicWind.Default.{Trunk,Branch}.InertiaScale`. The per-group override
> exists but in practice should be left alone.

### 7.3 Tuning frequency — and why it also controls amplitude

**Frequency is not just speed.** Stiffness is derived from the frequency you author:

```
k = (2*pi*f)^2 * I          and       bend = torque / k
```

so **amplitude falls as 1/f²**. Double a group's frequency and it moves a quarter as
far; halve it and it moves four times as far. Frequency is the single most powerful
amplitude control in the system, and it is easy to reach for it thinking you are only
changing the *rate* of motion.

#### The noodling failure case

Short branches are where this bites. Curvature works out roughly as:

```
curvature  ~  1 / (f^2 * branchLength^2)
```

So at the **same authored frequency**, a short branch takes on far more curvature than
a long one — it has less mass and inertia to resist the wind it catches. Authored
frequencies that look right on a hero bough leave twigs and small shrubs wobbling
through huge arcs.

That reads as **noodling**: rubbery, spaghetti-like motion, tips describing big lazy
loops instead of flicking. It is not a damping problem and not a clamp problem — the
branch is simply too soft for its size, because its stiffness was derived from a
frequency chosen for something bigger.

**The fix is to raise frequency.** Because amplitude goes as `1/f²`, a modest increase
calms it down sharply — going from 2 Hz to 3 Hz more than halves the amplitude.

#### Let length do it for you: `LengthFrequencyVariation`

Rather than hand-tuning each group, this scales frequency by the branch's own length
(see 3.3):

```
f = default * (Branch.LengthReference / branchPathLength) ^ LengthFrequencyVariation
```

Shorter branches get proportionally higher frequency, which is both the correct
cantilever behaviour and exactly the anti-noodle correction described above — applied
automatically, per branch, instead of as a global compromise.

| Value | Effect |
|---|---|
| `0` | Length ignored. Every branch runs at the raw default, which is sized to be divided down and so reads far too fast until you lower it. |
| `0.5` (default) | Moderate separation. A good starting point. |
| `1.0` | Physically correct for a tapering beam, and makes curvature **length-invariant** — short and long branches take the same curvature. Drives the shortest branches hard enough that the frequency clamp starts doing real work. |
| `>1.0` | The shortest branches run away and the clamp does all the work, which flattens the distinction the law exists to create. Not recommended. |

The result is bounded by `Branch.LengthFrequencyMin` / `Max` (default **0.5–6 Hz**);
trunks use `Trunk.LengthFrequencyMin` / `Max` (default **0.5–5 Hz**). The bound is
applied to the **multiplier**, not to each bone, so an authored base-to-tip taper keeps
its ratio when it clamps instead of collapsing onto the limit. The window also widens
past a group whose own taper already sits outside it, so the bound restrains the
gradient rather than overriding you.

Trunks are **not** exempt: they run the same term against tree height, plus
`Trunk.LengthInertiaVariation` (default `0.8`), which grades bend amplitude by height
without touching the sway rate.

**Important:** this keys off **branch path length**, not segment length. Re-boning a
chain more finely will not change it, and grading segment lengths within a chain will
not either. If one branch behaves differently from its neighbour, the cause is that it
is genuinely a different *length*.

#### Two side effects of raising frequency

**It can get ringy.** Damping ratio is derived as `zeta = 3 / (2*pi*f*T)`, so raising
`f` at a fixed `SettlingTime` *lowers* the damping ratio — the bone oscillates more
before it settles. There is a floor at `0.005`, but if a group starts ringing after you
raise its frequency, lower `SettlingTime` to compensate.

**Too high aliases.** The sway integrator is analytically stable and will not blow up,
but above roughly half the simulation rate the motion aliases into buzz or jitter.
That is what the 12 Hz ceiling is protecting against; treat anything approaching it as
a warning that the length exponent is too aggressive for that asset.

#### Recipe

1. Author `Base/TipFrequency` for a **mid-sized** branch on the asset — not the biggest
   or the smallest.
2. Raise `LengthFrequencyVariation` from `0.5` toward `1.0` until the short branches
   stop noodling. This is almost always better than raising the group frequency, which
   would stiffen the large branches you already had right.
3. If the higher frequency causes ringing, lower `SettlingTime`.
4. Check with `DynamicWind.Debug.Bone.Enable 1`. Raising frequency lowers equilibrium
   amplitude, so it is also the way to pull bones **out** of the clamped (red) regime
   when they are pinned and unresponsive.



---

## 8. Tier 4 — Per-instance forces (`UDynamicWindForceComponent`)

Spawnable component, inherits `USphereComponent` so the editor's wireframe
sphere already shows the radius.

| Property | Default | Tuning |
|---|---|---|
| `Strength` (Pa) | `100` | **Pressure at the origin.** Multiplied internally by per-bone `DragArea` (m²) to produce force in Newtons. Reference values from the header tooltip:<br>· ~30 Pa = walking person<br>· ~100 Pa = vehicle pass<br>· ~500 Pa = grenade close-range<br>· ~1000 Pa = strong shockwave |
| `SphereRadius` (cm) | `800` | Inherited from `USphereComponent`. Bones farther than this from origin get nothing. |
| `FalloffPower` | `2.0` | Exponent on the radial linear-pressure falloff. `1` = linear, `2` = quadratic (default — smooth center, sharp edge), higher = concentrated near center. |
| `StrengthVarianceAmount` | `0.0` | Slow modulation amplitude. `0` = constant, `1` = oscillates between `0` and `2×Strength`. |
| `StrengthVarianceFrequency` (Hz) | `0.3` | How fast the slow modulation cycles. Combined with a per-actor position seed so multiple emitters don't pulse in unison. |

Internally, the strength is converted back to an effective wind speed
(`v = √(2·P/ρ)`) and run through the same drag/shedding code as global wind.
That means a "windy area" force volume gets the same turbulence, shedding, and
gust modulation as the global wind field — you can drop one near a fan, a
turbine, a jetpack jet, or a chopper downwash and it feels consistent with
the world wind.

### Push capsules (`UDynamicWindPushCapsuleComponent`)

Direct contact force — no aerodynamics, no shedding, no turbulence. Use for
character contact (player wading through grass), vehicle hulls grazing
foliage, doors swinging through brush.

| Property | Notes |
|---|---|
| `A`, `B` (cm) | Endpoints of the capsule axis. |
| `Radius` (cm) | Capsule radius. |
| `Strength` | Direct force scale. Default `1000` — higher than force volumes because there's no `DragArea` multiplier. |
| `PenetrationFalloff` | Exponent on penetration depth. `1` = linear, `2` = quadratic. Higher concentrates push near the surface. |

---

## 9. Promotion & demotion — how instances earn their own track

Not every visible foliage instance runs its own integrator. To keep GPU cost
sane, DynamicWind uses a two-tier scheme:

- **Cardinal pool (shared, cheap):** Instances not under any per-instance force
  share a small pool of pre-computed simulation tracks (one per directionality
  slot). All instances in a slot look identical.
- **Per-instance track (promoted, individual):** When a force volume or push
  capsule overlaps an instance, it's *promoted* to its own integrator track
  with private state. This is what makes localized gameplay events read
  individually instead of as a synchronized wave across all foliage.

### 9.1 The lifecycle

```
Cardinal (pool)
      │ force touches; seeds from cardinal
      ▼
Promoted (active)
      │ force leaves
      ▼
Decay (grace: DemoteGracePeriod)
      │ grace expires; forces clear
      ▼
Fading (blend toward cardinal: DemoteFadeDuration)
      │ fade completes
      └──────────────► Cardinal (pool)
```

Fading tracks remain alive and continue occupying the per-instance pool. A force
re-touch during fade cancels the fade and resumes the private track.

1. **Cardinal (default).** Instance reads from the shared cardinal pool.
2. **Promotion.** A force overlaps the instance → it gets its own track. The
   new track *seeds* its initial bend state from the cardinal pool, so the
   promotion is invisible — no pop at the moment of touch.
3. **Active.** Track integrates per-frame as long as any force touches it.
4. **Decay.** When no force touches the instance anymore, a grace timer starts.
   The track keeps running under global wind while it relaxes, but counts as
   inactive against the cap.
5. **Fade-out.** When the grace period expires, forces are cleared and the
   track remains alive while its output blends toward the matching cardinal
   state over `DynamicWind.DemoteFadeDuration` seconds. The cardinal slice is
   kept integrating during this blend so the target remains current. Trunk
   bones use the full fade window; branch bones converge faster according to
   `DynamicWind.DemoteFadeStagger`.
6. **Demotion.** When the fade completes, the track is freed and the instance
   returns to the cardinal pool. A committed slot with fade duration `0` skips
   the blend; a slot outside the committed cap also demotes immediately.

### 9.2 The decay timer (`DynamicWind.DemoteGracePeriod`)

| CVar | Default | What it does |
|---|---|---|
| `DynamicWind.DemoteGracePeriod` (s) | `3.0` | Grace period after the last force frame. When it expires, the track enters fade-out. |
| `DynamicWind.DemoteFadeDuration` (s) | `0.4` | Duration of the output blend toward the matching cardinal state. `0` skips the blend for committed slots. |
| `DynamicWind.DemoteFadeStagger` | `2/3` | Branch fade stagger. Clamped below `1.0`; at `2/3`, branches converge in one-third of the full fade window while trunks use the full window. |

The grace period lets the track relax under global wind before fade-out begins.
During fade-out, forces are cleared and the output blends toward the matching
cardinal state rather than snapping directly to it. **Roughly: the grace period
should be at least one or two settling-times of the asset's slowest sway.**
Trunks default to ~4 s settling time; 3 s provides less than one settling time
for slow trees, while 5+ s provides more margin for hero trees.

### 9.3 Trade-off

- **Higher `DemoteGracePeriod`** → more time for the track to relax before
  fade-out, but more concurrent tracks alive and more pressure against
  `MaxActiveInstances`.
- **Lower `DemoteGracePeriod`** → cheaper, but starts fade-out sooner; the fade
  duration controls how long the visual blend lasts.
- **Default `3.0`** is a reasonable middle ground for most projects.

`DynamicWind.DemoteFadeDuration` defaults to `0.4 s`. It controls the blend from
per-instance output to the matching cardinal output after the grace period.
`0` restores immediate demotion for committed slots. The value is clamped to a
non-negative duration.

`DynamicWind.DemoteFadeStagger` defaults to `2/3` and is clamped below `1.0`.
Trunk bones use the full fade window; branch bones converge faster. At `2/3`,
branches complete in the first one-third of the fade window. A force that
re-touches a fading instance clears the fade and resumes its private track.

### 9.4 Interaction with `MaxActiveInstances`

The per-asset `MaxActiveInstances` cap counts **active, grace-period, and fading**
tracks. Total occupancy can last approximately `DemoteGracePeriod +
DemoteFadeDuration`. Two consequences:

- In scenes with lots of brief force events sweeping across foliage, the cap
  can fill with grace-period and fading tracks even when very few instances are
  currently under force.
- When the cap is hit and a new instance needs promotion, an existing track may
  be reclaimed outside the normal grace/fade lifecycle. That reclamation can
  show a pop, so cap hits remain visible artifacts rather than only budget
  alarms.

### 9.5 Symptoms

| Symptom | Likely cause |
|---|---|
| Visible pop when foliage exits a force region | Increase `DemoteGracePeriod` to allow more relaxation, or increase `DemoteFadeDuration` to lengthen the blend. |
| Foliage near a force not responding individually | Cap hit. Bump `MaxActiveInstances` for the asset, or lower `DemoteGracePeriod` to free decaying tracks faster. |
| First frame after a force touches an asset looks fine | That's promotion seeding from cardinal — by design. |
| A fading instance is touched by a force | The fade is cancelled and the private track resumes. |

---

## 10. Recommended tuning workflow

Two-pass: get the asset feeling right alone, then re-check it in context with
wind dialed up/down.

### Pass 1 — asset in isolation

1. **Designate groups.** Put trunk bones in a group with `bIsTrunkGroup =
   true`, branches in their own groups. The taper basis (chain ratio for
   branches, Z/SkeletonHeight for trunks) only flips when this is right.
2. **Frequency.** Watch the asset under steady wind (`DynamicWind.OverrideSpeed
   8`). Time how long one back-and-forth cycle takes; that's `1/f`. Adjust
   `BaseFrequency`/`TipFrequency` until cycles look right at base and tip.
   - Trunks: `0.3 – 1.5 Hz`. Tip a bit faster than base.
   - Branches: `1.5 – 5 Hz`. Tips noticeably faster if you want shimmer.
3. **Settling time.** Briefly punch wind down to `0` and watch how long it
   takes to settle. `BaseSettlingTime`/`TipSettlingTime` in seconds. Less
   ringing → lower number. Heavy/wet leaves → higher.
4. **MaxBend.** Push wind up (`DynamicWind.OverrideSpeed 20`). Make sure the
   silhouette never clips into nearby walls/ground. If it's still timid,
   raise `TipMaxBend`. If it punches through geometry, lower it OR enable
   `bUseHardBendClamp`.
5. **TipFalloffPower.** If the chain feels "uniformly noodly" tune up
   (`>1`). If only the very tip moves, tune down (`<1`).
6. **InertiaScale.** If the asset feels *correct* in shape but the response
   is too twitchy or too soggy, tune this without touching frequency.
7. **WindResponseScale.** Last-mile knob to balance one group against the
   others without re-tuning everything.

### Pass 2 — flutter and storms

1. Isolate the flutter layer to see *just* the buffeting:
   `DynamicWind.Flutter.DebugIsolate 1`.
2. Tune `FlutterFrequency` (per group) until shimmer reads at calm winds.
3. Ramp wind up. Tune the world `FlutterFrequencyScaleEnd` and
   `FlutterAmplitudeScaleEnd` until storm shimmer reads.
4. `DynamicWind.Flutter.DebugIsolate 2` to see sway alone — confirm it's
   not riding on top of unwanted flutter.
5. `DynamicWind.Flutter.DebugIsolate 0` to return to normal.

### Pass 3 — in context

1. Drop the asset in a scene with the actual wind feed.
2. Sanity-check at calm, normal, and gale conditions. Use
   `DynamicWind.OverrideAmplitude` to drive amplitude directly while
   debugging.
3. Place a `UDynamicWindForceComponent` near it and verify localized
   response. Strengths of `100–500 Pa` are typical for gameplay events; a
   `2000+ Pa` short-radius force reads as an explosion.

---

## 11. Mental model: how the two modes compose

Both modes integrate **second-order spring-mass-damper** dynamics on a bend
vector (an angular-axis vector — its magnitude is the bend angle in radians,
its direction is the rotation axis). Sway and flutter each have their own
independent state so one can't damp the other; only their sum is converted to
a rotation at output.

```
             Torque (drag + force volumes + push capsules)
                          │
                          ▼
              ┌─── Sway (Mode L) ───────┐
              │  underdamped spring,    │
              │  damping from           │
              │  SettlingTime,          │
              │  driven by drag torque  │
              └────────┬────────────────┘
                       │ sway bend
                       ▼
                                          +
                                          │
              ┌─── Flutter (Mode H) ────┐  │
              │  critically-damped      │  │
              │  spring, frequency      │  │
              │  ramps with wind speed, │  │
              │  driven by              │  │
              │  vortex-shedding lift   │  │
              └────────┬────────────────┘
                       │ flutter bend
                       ▼
                    bend rotation = axis-angle(sway + flutter)
                       │
                       ▼
        local rotation = bend rotation              (force mode)
        local rotation = bend rotation × cardinal   (parametric mode)
```

The **flutter is always on** even at low wind, because the shedding bank
samples a low-frequency phase even when amplitude is small. That's by
design — it's what keeps grass and leaves "alive" when nothing else is
happening. The wind ramp scales its intensity and frequency upward as wind
picks up.

---

## 12. Debugging cheat sheet

### 12.0 Debug views (`DynamicWind.Debug.*`)

Four in-world visualizations, all off by default, plus a separate editor-only viewer
(12.0.7). **Start here** — the bone viewer in particular answers the question that
decides which knob to reach for: *is this bone against its clamp or not?*

| Mode | Reach for it when |
|---|---|
| `DynamicWind.Debug.Arrow.Enable 1` | You need to know whether force is *arriving* at all. |
| `DynamicWind.Debug.Ring.Enable 1` | You are debugging **promotion / demotion** — which instances own a track. |
| `DynamicWind.Debug.Bone.Enable 1` | You are debugging **motion**: clamping, and how energy is distributed across the asset. |
| `DynamicWind.Debug.Body.Enable 1` | You are debugging **the bake**: mass, drag, inertia, thickness. |
| `DynamicWind.Debug.Tracks 1` | You are debugging **budget**: is the track pool full, which assets are starved, what is memory doing. |

#### 12.0.1 You must promote an instance first

**The bone and body views only draw instances that own a per-instance track slot.**
They build their list from live track slots, so anything still animating from the
shared cardinal pool is invisible to them no matter how the CVars are set. This is the
single most common reason "the debug view does nothing."

To promote something, put a force on it — drop a `UDynamicWindForceComponent` (or a
push capsule) near the foliage. That is what moves an instance from the cardinal pool
to its own track (see section 9). The ring view is the fastest confirmation: if there
is no ring, there is no track, and bone/body will stay empty.

`DynamicWind.Debug.Bone.InstanceCount` (default `16`) caps how many promoted instances
get drawn, for **both** the bone and body views. On a dense scatter, drop it to `1`–`2`
so you are looking at one plant instead of a thicket of overlapping gizmos.

#### 12.0.2 Ring view — promotion lifecycle

One ring at the base of every live track, coloured by lifecycle state:

| Colour | State |
|---|---|
| **Green** | Driven — force-touched within `Ring.ActiveSeconds` (default `0.05`) |
| **Yellow** | Coasting — still owns the track, inside the `DemoteGracePeriod` window |
| **Red** | Fading — blending back toward the cardinal animation |

This is the view for "why did this instance stop reacting", for watching
`MaxActiveInstances` starve a dense scatter, and for confirming a force volume actually
covers what you think it does. Knobs: `Ring.Radius`, `Ring.Segments`,
`Ring.ActiveSeconds`.

#### 12.0.3 Bone view — clamping and energy distribution

Per-bone oscillator state on the promoted instances: a **cyan** sway vector along each
bone's lean, and an **orange** flutter amplitude disc at its tip. Either turns **red**
when that mode is at or past its bend limit.

Read it two ways. *Locally*, red answers which knob to reach for. *Globally*, the
relative vector lengths across the asset show where the energy actually is — a trunk
with long vectors and dead tips is a different problem from lively tips on a rigid
trunk, and the picture tells you which taper is wrong before you touch a number.

Knobs: `Bone.SwayScale` / `Bone.FlutterScale` (cm per radian — raise to see small
motion), `Bone.Threshold` (hide bones below this bend), `Bone.ClampThreshold`
(fraction of the limit that counts as clamped, default `0.98`).

#### 12.0.4 Body view — what the bake produced

Draws the *physical properties* the solver is working from, at true world scale, so you
can compare them against the mesh silhouette. All sub-gizmos require
`Body.Enable 1`; `SectionRing` is the only one on by default.

| Sub-mode | Colour | Shows |
|---|---|---|
| `Body.SectionRing` | hot yellow | Structural cross-section radius at each joint, from base-mesh volume. Compare against the trunk/branch silhouette — a ring far off the geometry means the bake misread that cluster. |
| `Body.AreaRing` | spring green | A disc whose **area** equals the bone's drag area. The gap against the section ring is how much sail it carries per unit wood. |
| `Body.Gyration` | violet | Radius of gyration `sqrt(I/m)` at the centre of mass — the lever the geometry implies. |
| `Body.MassRing` | amber | A sphere of the bone's mass at the bake density, so it reads as a true length. Position shows where the weight sits. |
| `Body.FrequencyHeat` | ramp | Colours each bone by its resolved sway frequency between `FrequencyHeatMin` / `Max` (default `0.5`–`6` Hz). Not a measurement — it has its own scale and floor so it stays legible. |

`DynamicWind.Debug.Body.UseAggregate` switches what those describe: `0` (default) is the
bone's **own** geometry, which is what you can check against the mesh; `1` is the whole
outboard **subtree**, which is what the solver actually integrates. Flip to `1` when the
question is "why does this bone bend like that", stay at `0` when it is "did the bake
measure this joint correctly". Section radius is always per-joint either way.

Each sub-gizmo has a `*Scale` multiplier, and `Body.MinRadius` (default `0.5` cm) keeps
sub-millimetre tips visible.

#### 12.0.5 Arrow view — the force field

The wind force vector field on a configurable grid: the actual forces reaching foliage,
including force components and push capsules. Knobs: `Arrow.CellSize`, `Arrow.Scale`,
`Arrow.MaxForce`. Needs no promotion — it draws the field, not the instances.

#### 12.0.6 Track pool HUD - budget and memory

An on-screen readout rather than an in-world gizmo, and the one view here that needs
**no promotion and no force**: it reports the pool itself, so it works the moment you
enable it.

```
DynamicWind.Debug.Tracks 1     pool occupancy + bone-state map
DynamicWind.Debug.Tracks 2     the above plus the per-asset table
```

The first line and bar are slot occupancy - committed tracks against pool capacity.
When `unmet` is non-zero, instances asked for a track this frame and did not get one,
so they fell back to the shared cardinal animation and **will look dead no matter what
you tune on the asset**. That makes this the view that explains a whole class of "the
wind stopped working" reports, where the Ring view can only show one instance at a time.

The second bar is the bone-state buffer drawn as an **address-space map**: every
allocation at its real offset, **blue** for cardinal regions and **green** for
per-instance chunks, with dark gaps being genuinely free space. Because the offsets are
real, a cardinal region pinned near the top of the buffer draws at the right-hand end
and its free space shows as an interior hole - which is the difference between
fragmentation and ordinary headroom.

Below it, `N allocations / N free runs / largest <size>` is the fragmentation reading,
and it turns amber when free space is split across more than one run. **`largest` is
the number that matters**: once the biggest single run is smaller than what an asset
needs, the buffer grows and the watermark ratchets up even while the total free figure
still looks comfortable.

Tier 2 adds a row per asset - `Committed`, `Min`, `Peak`, `Unmet` and `Bone Mem`.
`Peak` shows `-` rather than `0` until the first GPU readback of that asset's
generation lands, which is a different state from idle. Cardinal cost is charged **per
asset** (8 directionality slices x bone count) and does not vary with instance count,
so a library of many assets at low density can spend most of the buffer on cardinal
regions for foliage it is barely instancing - visible here as a mostly blue map.

Knobs: `Tracks.MaxRows` (default `10`; overflow is summarised, not dropped, so the
totals always reconcile) and `Tracks.SortBy` (`0` unmet descending - worst first, `1`
committed, `2` name).

The HUD also registers a `DynamicWindTracks` show flag under **Show > Developer**,
defaulted on, so the CVar stays the single switch; the flag is a per-viewport override.

#### 12.0.7 Editor viewer — Wind Mass Viewer tab

Separate from the CVar views: opening a wind-enabled skeletal mesh auto-opens a **Wind
Mass Viewer** tab in the Skeletal Mesh Editor, with matching gizmos in the preview
viewport. It reads the baked data directly, so it needs **no promotion and no force** —
this is the fastest way to inspect a bake in isolation.

Select a bone in the Skeleton Tree (or click a gizmo — selection is shared) and the
panel lists that bone's baked values: mass, drag area, inertia about CoM, bone length,
CoM/CoP offsets, cross-section radius, longest path arc length and shedding
coefficient, for both the bone itself and its subtree. **Copy Bone Data** puts the lot
on the clipboard as tab-separated text.

| Toggle | Draws |
|---|---|
| Show Center of Mass | Sphere at the bone's centre of mass. |
| Show Center of Pressure | Sphere at the centre of pressure — the point wind actually levers against. |
| Show Inertia | Sphere at the CoM whose radius is the radius of gyration, at true scale. |
| Show Drag Area Disc | Disc at the CoP whose **area** equals the drag area, facing along the bone axis, at true scale. |
| Show Section Ring | The measured cross-section in the bone's own section plane, at true geometric scale. |
| Show All Bones | Draws every bone, not just the selected one. Non-selected bones dim only while something is selected. |
| Field | Switches every gizmo between **Self** (this bone's geometry) and **Subtree** (what the solver integrates) — the editor equivalent of `Body.UseAggregate`. |
| Sphere Scale | Multiplier on the mass and CoP spheres only. Inertia, drag-area and section-ring gizmos are always true scale. |

**The true-scale ones are the useful ones.** Mass and CoP spheres are magnitude-mapped,
so their size is arbitrary and only meaningful relative to each other; inertia,
drag-area and section-ring are real lengths you can hold against the mesh.

**Reading the red:** red means that mode is pinned at its bend limit, so *input*
knobs (`WindResponseScale`, drag coefficients, wind speed) will do nothing to it —
only raising `MaxBend` will. If nothing is red and foliage still won't move, the
opposite applies: it is stiffness-limited, and `InertiaScale` or frequency is the
knob. Note the red flag is exact for flutter and for rigid/hard-clamped sway, but
soft-limited sway bones never formally clamp.

### 12.1 Symptom table

| Symptom | Try |
|---|---|
| Asset stuck in bind pose | `DynamicWind.LogBoneDerivation 1`, re-register asset (touch any physics CVar), open the JSON in `<ProjectSaved>/DynamicWind/<AssetName>.json`. Check `Mass`/`InertiaKgM2`/`DragArea` are non-zero. If zero, the bake hasn't finished or the mesh has no source `FMeshDescription`. |
| Asset stuck in bind pose, was working | Bake invalidated — check that `DynamicWind.Mode` is `1`, asset's `bIsEnabled` is true, and FeatureLevel is SM6. |
| Flutter is buzzing/aliased | Per-group `FlutterFrequency` is too high. Lower it, or reduce `FlutterFrequencyScaleEnd` on the wind ramp (Tier 1). |
| Sway dies too fast / never settles | `SettlingTime` does what it says: low = damped, high = ringy. |
| Whole tree pulses uniformly | Branches and trunk share a sim group, or `TipFalloffPower` is so low that every bone hits Tip values immediately. |
| Force volume has no effect | Sphere radius too small (it's cm — `100` is one meter), `Strength` too low (try `200+` for a noticeable push on dense foliage), or per-instance limit hit — check `STAT_DynamicWind` for `Active Forces` and `Per-Slot Forces`. |
| Wind intensity ramps up too slowly with wind speed | Bump `FlutterAmplitudeScaleEnd` above `FlutterAmplitudeScaleStart` (Tier 1). Verify `FlutterWindRampEnd` matches your project's storm wind speed. |
| Want to A/B without re-saving | Use `DynamicWind.OverrideSpeed`/`OverrideAmplitude` and the `DynamicWind.Default.*` CVars. They invalidate render state on change and reapply. |
| Branch won't bend further no matter what | It is clamped. Confirm with `DynamicWind.Debug.Bone.Enable 1` (red = pinned). Raise `MaxBend` — the authored value is a **total budget for the whole branch in radians**, so `1.57` is 90° end to end. Input-side knobs cannot move a clamped bone. |
| Trunk barely bends under wind | Trunks are usually nowhere near their clamp, so `MaxBend` is inert. Lower `DynamicWind.Default.Trunk.InertiaScale` (bend ∝ 1/InertiaScale) or lower trunk frequency. |
| Short branches look rubbery / noodle | `LengthFrequencyVariation` too low — shorter branches should sway faster (3.3). Raise toward `1.0`. |
| Foliage differs after a re-bake | The bake format or analyzer changed and the DDC key was bumped. Compare `self.com_offset_cm` against `self.cop_offset_cm` in the JSON dump: equal offsets indicate fallback to the area centroid for open or degenerate geometry. |

### Stat group

`stat DynamicWind` shows:
- Active Forces / Active Push Capsules — what's registered
- Registered Assets / Active Batches — bake/registration health
- Visible Instances / Alive Slots — per-instance budget pressure
- Per-Slot Forces / Per-Slot Capsules — how many bones are getting
  per-instance forcing this frame (high = expensive)
- Bone State / Bone Data / Leaf Path buffer memory

### Per-bone derivation dump

```
DynamicWind.LogBoneDerivation 1
```

Then touch any physics CVar (e.g. `DynamicWind.Default.Trunk.BaseFrequency`)
to trigger re-registration. JSON appears in
`<ProjectSavedDir>/DynamicWind/<AssetName>.json` with every bone's resolved
mass, inertia, drag area, stiffness, damping, damping ratio, frequency,
max bend, and the underlying baked mesh data.

This is the single best tool for understanding what the system *thinks* your
asset is. If a bone is misbehaving, this dump tells you whether it's a
mesh-bake problem, a group-resolution problem, or a tuning problem.

---

## 13. Things that look like tuning knobs but aren't

- **`Influence` / `bUseDualInfluence` / `MinInfluence` / `MaxInfluence` / `ShiftTop`**
  in a sim group scale the bend at output, but they aren't the primary
  intensity knobs. The **global intensity knob is `WindAmplitude`** (Tier 2);
  the **per-asset intensity knob is `WindResponseScale`** (Tier 3).
- **`DynamicWind.PreferAsyncCompute`** is a perf knob, not a tuning knob.
  Safe to enable on platforms that report `GSupportsEfficientAsyncCompute`.
- **`DynamicWind.Cull.UseDeformingHint`** skips simulation for Nanite
  instances no view is animating — perf, not look.
- **Push capsule `Strength`** is direct force, not pressure. Don't compare
  numerically to force-component `Strength` (which is pressure in Pa).

---

## 14. Glossary

- **Sway (Mode L)** — slow, low-frequency body motion. One spring-mass-damper
  per bone, driven by aerodynamic drag torque. Underdamped — the bone
  oscillates around its equilibrium.
- **Flutter (Mode H)** — high-frequency shimmer/buffet. Critically-damped
  spring-mass-damper driven by vortex-shedding lift (the lateral force a
  bluff body generates as wind sheds vortices off its sides). Always on.
- **Stylized/cardinal rotation** — the legacy art-driven base rotation used by
  `DynamicWind.Mode 0`. The spring-mass integrator still runs in that mode;
  force mode (`DynamicWind.Mode 1`) selects the force-mode base rotation and is
  the default.
- **Cardinal animation** — a *batching optimization*, not a mode. Foliage
  instances not currently affected or promoted by per-instance forces share a
  small pool of pre-computed simulation tracks (the "cardinal slice"). The
  moment an instance is touched by a force volume / push capsule it's
  promoted to its own per-slot integrator track. Independent of whether the
  project is running force mode or stylized mode.
- **Per-instance track** — a slot in the GPU pool that runs the full
  integrator for one visible instance under active force. Limited (default
  256/mesh). Beyond the cap, instances fall back to the shared cardinal pool.
- **Trunk bone** — bone in a group with `bIsTrunkGroup = true`. Uses full
  outboard-subtree mass/drag/inertia and subtree CoP in the active provider path.
  Trunk taper is by world-Z height.
- **Branch bone** — everything else. Also uses full outboard-subtree mass/drag/
  inertia and subtree CoP in the active provider path. Taper is by chain ratio
  (`IndexInBoneChain / (NumBones - 1)`).
- **Center of Pressure (CoP)** — area-weighted centroid; lever arm origin for
  wind forces. Drag and shedding torques are taken about the parent joint
  using the CoP, so they feel like they act on the right physical point.
- **Modal `InertiaScale`** — correction factor (set globally at Tier 1)
  applied to baked rigid-body inertia so the bone responds like a continuous
  bending beam, not a stiff
  rod. Trunks use a bigger correction (10×) than branches (1×) by default.

---

## 15. Where to dig further

- `Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Public/DynamicWindSkeletalData.h`
  — every tunable simulation-group field, with tooltips.
- `Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Public/DynamicWindParameters.h`
  — every world-level parameter.
- `Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Public/DynamicWindForceComponent.h`
  — the force-component contract and clamps.
- `Engine/Plugins/Experimental/DynamicWind/Shaders/DynamicWindEval.usf`
  — the integrator and torque accumulator (the actual physics).
- `Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Private/DynamicWindMeshAnalyzer.cpp`
  — how mass / drag area / inertia are baked from the mesh.
- `Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Private/DynamicWindProvider.cpp`
  — how per-bone spring stiffness, damping coefficient, and inverse inertia
  are derived from your authored frequency / settling-time / inertia-scale.

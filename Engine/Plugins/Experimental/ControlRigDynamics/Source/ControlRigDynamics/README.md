---
name: ControlRigDynamics
purpose: 'Runs a fast, cosmetic position-based particle simulation inside a Control Rig graph to drive secondary motion (hair, cloth tails, straps, jiggle) on bones, and blends the result back onto the pose'
status: experimental
---

## Status

Experimental runtime module. The simulation is a lightweight position-based particle solver (XPBD), using
Verlet integration to advance particle motion. It is exposed as RigVM nodes and hierarchy components.
It is a cosmetic secondary-motion sim, with no one-way or two-way world interaction. It targets cheap,
stable, art-directable motion that tracks an animation pose. The public node and component API is not
yet stable.

## Usage Notes

- The code is three layers. The bottom layer (`RigParticleSimulation`) is the bare particle math. It
  carries no Control Rig types. `FRigDynamicsSolver` connects that math to the hierarchy. The RigVM nodes
  and components form the top layer. Respect this boundary when adding code.
- A rig drives the simulation through components attached to bones (solver, particles, colliders,
  constraints, cone limits, confiners). Mutable rig units spawn and step. Non-mutable units query state.
  The solver instantiates lazily on the first step.
- `Step Dynamics Solver` inputs have non-obvious contracts. For `DeltaTimeOverride`: zero uses the execute
  context time, positive overrides it, negative skips the step. `Alpha` of zero or less bypasses the
  simulation (pass-through). Set `bTrackVelocitiesDuringPassThrough` to keep tracking particles during
  pass-through, so velocities are valid when `Alpha` rises again.
- Choose the simulation space to suit the motion. `Component` or `ReferenceBone` localize the sim, so the
  character can move through the world without adding unwanted velocity to the secondary motion. `World`
  lets character motion induce velocities. Raise the `SpaceMotion` scales to feed some of that motion back
  in.
- `ComponentTransformSource` sets how the solver reads the owning component transform. The step runs on a
  worker thread during parallel animation evaluation, so a `Live` read can race game-thread writes.
  `StartOfFrameSnapshot` (the default) avoids the race, at the cost of about one frame of lag.
  `PredictOnStall` reads live, and dead-reckons only the frames where the read stalls.
- The `ControlRig.Dynamics.*` CVars override per-asset settings at runtime for debugging. The
  `ControlRigDynamicsEditor` module provides the UI for them.

## Testing

- No automated tests. To verify, wire the nodes into a Control Rig. Observe the result in the Control Rig
  editor and in PIE.

## Dependencies

- `PhysicsControl` is a public dependency, because public headers reuse its force and space types
  (`EPhysicsControlForceType`, `EPhysicsControlSpace`, `FPhysicsControlData`). Keep that shared API small.
  Several `FRigDynamics*` settings structs mirror `ControlRigPhysics` equivalents, and are expected to stay
  in sync.
- The `RigParticleSimulation` layer must not reference Control Rig or RigVM types. It is meant to move into
  its own plugin or into Chaos later, so keep that layer standalone.

## Adding new code

- Where does it belong? Math and solve logic with no Control Rig dependency go in `RigParticleSimulation`.
  Control Rig glue goes in `FRigDynamicsSolver`. Artist-facing behaviour goes in a node or component file.
- Adding a constraint or collision type? The constraint solve order in `RigParticleSimulation.cpp` is
  intentional. Skeletal (bone-length) constraints run last, to limit stretch. Add new work in that order.
  Particles must stay in root-to-leaf order, so parents solve before children.
- Changing a serialized layout? Add an entry to `FRigDynamicsObjectVersion` above `VersionPlusOne`. Gate
  the read on it. The version GUID must not collide with the `ControlRigPhysics` or `PhysicsControl`
  version GUIDs.
- Public and Private: the components, the data structs, the execution node structs, and the bare simulation
  API are the consumer and graph API, so they belong in `Public/`. The solver, its helpers, and the version
  header stay in `Private/`.

## Deviations

- The `RigParticleSimulation` layer is kept free of Control Rig types, unlike the rest of the module.
  Reason: it is intended to move into its own plugin or into Chaos, so the math must not depend on Control
  Rig.

## See also

- `../ControlRigDynamicsEditor/README.md`: debug tab and CVar bindings for this module.
- `../../ControlRigPhysics/Source/ControlRigPhysics/README.md`: sibling plugin. It shares the
  `PhysicsControl` types and the component-plus-rig-unit pattern. It runs a full Chaos rigid-body sim,
  instead of this cosmetic solver.

# UAFSandboxStateTreeUX icons

Exported from `uaf-web-ux/src/lib/icons.js` (commit c9612a2), one file per entry in the `I` object, at default options.

Conversion rules:
- The `SVG()` wrapper attributes are kept: `viewBox="0 0 14 14"`, `fill="none"`, `stroke-linecap="round"`, `stroke-linejoin="round"`, `stroke-width` 1.4 by default (or the icon's own default: caretD/caretR/caretL/back/fwd 1.6, condC/reenter 1.7, check 2).
- `width`/`height` are set to 14 (the web default was 13), and `xmlns` is added.
- Every `currentColor` is now `#FFFFFF`, so a Slate brush tint colours the icon. Per-path overrides (fill, stroke, stroke-width, opacity, transform) are kept.
- Exceptions: `tickOk` and `tickNo` keep their hard-coded dark tick/cross strokes (`#14261a`, `#2a1010`). These are cut-outs drawn over a white disc, so a tint changes the disc colour but the mark stays dark.
- No icon takes options that change its shape. The only options are `w`, `h` and `sw`. `plusC` has no filled variant in the source, so there is no `plusC_filled.svg`.

Every file uses viewBox `0 0 14 14`.

| File | viewBox | Depicts / where the design uses it |
|---|---|---|
| group.svg | 0 0 14 14 | Hooked "descend into children" arrow. Group node type in the State Tree outliner (stateTree/model.js) and the SCV state card's type chip |
| state.svg | 0 0 14 14 | Right arrow. State node type (stateTree/model.js), and the SCV transition card glyph for an outgoing transition |
| conduit.svg | 0 0 14 14 | Filled hub with four spokes. Conduit node type (stateTree/model.js), SCV state card chip and large mark |
| kids.svg | 0 0 14 14 | Three horizontal lines. "Children" list marker in panels, Outliner and Details |
| caretD.svg | 0 0 14 14 | Down chevron. Expanded-row caret everywhere (TreeNode, SCV KidRow, StateCard, TransitionCard) |
| caretR.svg | 0 0 14 14 | Right chevron. Collapsed-row caret; SCV collapse/expand of the Incoming/Outgoing columns |
| caretL.svg | 0 0 14 14 | Left chevron. SCV collapse/expand of the Incoming/Outgoing columns |
| cond.svg | 0 0 14 14 | Two lines, each with a dot in the middle. SCV state card region header for Enter Conditions; fallback condition glyph in TreeNode, State Graph and conditions.js |
| task.svg | 0 0 14 14 | Two check rows with lines. SCV state card region header for Logical Tasks; Layer Stack |
| dotEnd.svg | 0 0 14 14 | Line ending in a filled dot. SCV transition card glyph for an incoming transition; end marker in several panels |
| condC.svg | 0 0 14 14 | Letter C. Marks a transition that has Conditions (SCV TransitionCard; also Anim Tree, Chooser, Control Rig graph, System) |
| tickOk.svg | 0 0 14 14 | Filled disc with a dark tick. A true (non-negated) condition row in the SCV StateCard/KidRow; Chooser, Details |
| tickNo.svg | 0 0 14 14 | Filled disc with a dark cross. A negated condition row in the SCV StateCard/KidRow; Details |
| check.svg | 0 0 14 14 | Check mark. Checkbox tick in menus and rows (ContextMenu, Details, Variables, many panels) |
| undo.svg | 0 0 14 14 | Counter-clockwise arrow. Reset to default (Details, IK Rig/Retargeter scenes) |
| circle.svg | 0 0 14 14 | Plain ring. Generic asset/tile glyph in panels.js |
| x.svg | 0 0 14 14 | Cross. Remove/close buttons (SCV ModBox, StateCard, TransitionCard; AssetBar tabs; Variables) |
| search.svg | 0 0 14 14 | Magnifier. Search fields (Details, Chooser, Layer Stack) |
| save.svg | 0 0 14 14 | Floppy disk. Save button in the State Tree outliner toolbar |
| browse.svg | 0 0 14 14 | Folder. Browse-to-asset button in the State Tree outliner toolbar; Layer Stack |
| back.svg | 0 0 14 14 | Left chevron (navigation). History Back in the State Tree outliner toolbar |
| fwd.svg | 0 0 14 14 | Right chevron (navigation). History Forward in the State Tree outliner toolbar; Chooser |
| gear.svg | 0 0 14 14 | Cog. Settings button in the State Tree outliner toolbar; Details, browser, IK panels |
| plusC.svg | 0 0 14 14 | Plus in a ring. Add buttons: SCV Add condition/task/modifier/transition, "Assign animation pose task", SCV column add; Details, Variables, Functions |
| trash.svg | 0 0 14 14 | Bin. Delete (SCV TransitionCard delete transition; many list panels) |
| burger.svg | 0 0 14 14 | Three-line menu. Panel options menu button in most dock panels |
| eye.svg | 0 0 14 14 | Open eye. Visibility on (Layer Stack, Chooser, IK Retargeter op rows) |
| eyeOff.svg | 0 0 14 14 | Shut eye. Visibility off / preview (Layer Stack, Chooser, IK Retargeter op rows) |
| pose.svg | 0 0 14 14 | Stick figure. A cached pose in the Layer Stack |
| posePlus.svg | 0 0 14 14 | Stick figure with a plus. An additive cached pose in the Layer Stack |
| lod.svg | 0 0 14 14 | Mountains with a sun. LOD setting in the Layer Stack |
| pencil.svg | 0 0 14 14 | Pencil. SCV state card Animation Task header and edit button; IK Retargeter edit |
| fx.svg | 0 0 14 14 | Lowercase f with an x. Function / modifier entry (SCV ModBox and StateCard task rows, Add Modifier picker, function graph) |
| branch.svg | 0 0 14 14 | Trunk with a branch arrow. Branch node in the function graph; browser, Outliner, Details |
| grip.svg | 0 0 14 14 | 2x3 dot drag handle. Reorderable rows (Layer Stack, Details, Chooser, Proxy Table, IK solver stack) |
| grid.svg | 0 0 14 14 | Square grid. Grid toggle (Anim Clip, Curve) and table assets in panels.js |
| tri.svg | 0 0 14 14 | Triangle with an inner edge. Blend Space "Show Triangulation" toggle; Anim Tree |
| label.svg | 0 0 14 14 | Tag shape. Labels toggle (Blend Space, Proxy Table) |
| bolt.svg | 0 0 14 14 | Lightning bolt. Event / trigger (System, Outliner, Details) |
| fit.svg | 0 0 14 14 | Corner brackets round a box. Frame All / fit view (Anim Clip, Anim Tree, Blend Space, System) |
| treeRight.svg | 0 0 14 14 | Root with children to the right. Anim Tree layout direction: left to right |
| treeDown.svg | 0 0 14 14 | Root with children below. Anim Tree layout direction: top to bottom |
| treeLeft.svg | 0 0 14 14 | Root with children to the left. Anim Tree layout direction: right to left |
| treeUp.svg | 0 0 14 14 | Root with children above. Anim Tree layout direction: bottom to top |
| magnet.svg | 0 0 14 14 | Horseshoe magnet. Blend Space snap-to-whole-numbers toggle |
| tlStart.svg | 0 0 14 14 | Bar plus filled left triangle. Timeline transport: go to start (AnimGen timeline) |
| tlBack.svg | 0 0 14 14 | Bar plus small left triangle. Timeline transport: step back |
| tlPlay.svg | 0 0 14 14 | Filled play triangle. Timeline transport play; IK Rig/Retargeter scene play |
| tlPause.svg | 0 0 14 14 | Two thick bars. Pause (AnimGen timeline, IK scenes) |
| tlFwd.svg | 0 0 14 14 | Small right triangle plus bar. Timeline transport: step forward |
| tlEnd.svg | 0 0 14 14 | Filled right triangle plus bar. Timeline transport: go to end |
| tlLoop.svg | 0 0 14 14 | Two looping arrows. Timeline transport: loop toggle |
| clock.svg | 0 0 14 14 | Clock face. Time / duration (Anim Clip, panels.js) |
| marker.svg | 0 0 14 14 | Diamond. Notify or sync marker on a timeline (Anim Clip, Outliner, Details) |
| curve.svg | 0 0 14 14 | Bell curve. Animation curve (Anim Clip, Outliner, Control Rig) |
| bone.svg | 0 0 14 14 | Two joints joined by a bone. Bone rows (Skeleton, hierarchies, IK) |
| link.svg | 0 0 14 14 | Chain links. Tick dependency between System nodes; Curve, Details |
| linkIcon.svg | 0 0 14 14 | Filled dot with an arrow. One bone mapping to another in the Skeleton panel's bindings |
| meshGlyph.svg | 0 0 14 14 | Hexagon with a bone inside. Skeletal Mesh asset tile in panels.js |
| retargetGlyph.svg | 0 0 14 14 | Two bones with an arrow between them. IK Retargeter asset glyph (defined but not referenced elsewhere in src) |
| castGlyph.svg | 0 0 14 14 | Two frames joined by a bent arrow. CastMark beside an asset played through a chain of casts |
| codeGlyph.svg | 0 0 14 14 | Angle brackets around a slash. Verse/code panel tab in panels.js |
| warnIcon.svg | 0 0 14 14 | Warning triangle with a dot. Unresolved slot/bone warning (Skeleton, Skeletal Mesh) |
| funnel.svg | 0 0 14 14 | Three narrowing bars. Filter column / filter (Chooser, Control Rig hierarchy) |
| note.svg | 0 0 14 14 | Speech bubble. Row comment/note (Chooser, Proxy Table, CommentPopover) |
| plus.svg | 0 0 14 14 | Bare plus. Add a comment in an empty cell (Chooser, Proxy Table) |
| ovrNone.svg | 0 0 14 14 | Small hollow ring. Override state: not overridden (Hierarchy/Proxy Table) |
| ovrHere.svg | 0 0 14 14 | Filled disc. Override state: overridden here (Hierarchy/Proxy Table) |
| ovrInside.svg | 0 0 14 14 | Ring with a centre dot. Override state: overridden below (Hierarchy Table) |
| ovrHereInside.svg | 0 0 14 14 | Faded outer ring around a filled disc. Override state: overridden here and below (Hierarchy Table) |
| runner.svg | 0 0 14 14 | Running figure. Pose Search Database animations/rows; browser, Outliner |
| ctrlColl.svg | 0 0 14 14 | Circle with a slash. Control Rig collection tile in the UAF browser |
| reenter.svg | 0 0 14 14 | Two chasing arcs with arrowheads. Self-transition (re-enter) badge in the State Graph |
| propMods.svg | 0 0 14 14 | Two sliders. SCV badge strip and ModBox header for Modifiers; Add Modifier picker; State Graph |
| propEnter.svg | 0 0 14 14 | Arrow going into a doorway. SCV badge strip / State Graph badge for On Enter |
| propUpdate.svg | 0 0 14 14 | Circular refresh arrow. SCV badge strip / State Graph badge for On Update |
| propExit.svg | 0 0 14 14 | Arrow coming out of a doorway. SCV badge strip / State Graph badge for On Exit |
| condVar.svg | 0 0 14 14 | Pill with a dot. Variable condition kind (stateTree/conditions.js COND_KINDS), tinted by the variable's type |
| condBranch.svg | 0 0 14 14 | Two bars joined by a double arrow. Branch Window condition kind (stateTree/conditions.js COND_KINDS) |

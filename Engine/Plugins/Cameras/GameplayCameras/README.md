---
name: 'GameplayCameras'
purpose: 'A modular, data-driven camera system for Unreal Engine that evaluates layered camera rig trees driven by pluggable camera directors, with full Blueprint and editor tooling support'
status: '<experimental>'
---

## Purpose
* This module provides a fully featured, data-driven gameplay camera system for Unreal. Previously there had been no good solutions for this in the engine, aside from just using "SpringArmComponent" and a CameraComponent directly in your Pawn. This was fine for a rough prototype, but lacked most of the features seen in the camera system of a full game. 

## Status
* The plugin is experimental, but currently internal development of this plugin is limited. The plugin is being used to drive internal initiatives, but less focus is currently going into more general usage of the plugin. 

## Usage Notes
* The easiest way to integrate GameplayCameras into a project is to use the built-in AGameplayCamerasPlayerCameraManager class as your project's Player Camera Manager class. This acts as a drop-in replacement for the existing player camera manager, that automatically sets up the GameplayCameras system.
* There are multiple camera components in the GameplayCameras plugin, but UGameplayCameraComponent is the recommended option. The others are deprecated and may be removed in future.
* By default the camera system is separated into four layers that run in order.
    - Base Layer: The first layer executed. Sets default values that are shared throughout the camera system, e.g. shared post-process settings.
    - Main Layer: Where the player's active camera rigs live. 
    - Global Layer: Shared camera rig logic that you ideally only want to run once, even when blending between multiple camera rigs. (Collision Response and Weapon Recoil are a good examples).
    - Visual Layer: Cosmetic camera effects like camera shake. The camera system supports querying the "Pre Visual" camera result to get the logical gameplay camera state, before the visual layer runs. (See: GetPreVisualLayerEvaluatedResult). A common use-case for this may be to get a canonical aim-direction in a shooter game, unaffected by purely cosmetic effects like camera shake.
    - See DefaultRootCameraNode.h
    - See ``ActivatePersistentBaseCameraRig``, ``ActivatePersistentGlobalCameraRig`` and ``ActivatePersistentVisualCameraRig``. These functions are the interface for adding persistent camera rigs to these layers.
* The camera system makes use of a ``CameraDirector`` to decide which Camera Rig should be active every frame (normally on the Main layer)
    - There are multiple built-in CameraDirector classes that should fit the needs of most productions
    - BlueprintCameraDirector: Allows the camera director logic to be written in Blueprint
    - StateTreeCameraDirector: Uses a StateTree asset to decide the current active camera rig
    - PriorityQueueCameraDirector: Chooses the active camera rig based on priority. Highest priority wins.
    - SingleCameraDirector: For very simple uses cases where you just want a camera director that always returns a single camera rig.
    - Camera Directors can be nested. 
* A Camera Rig is composed of individual ``CameraNode``s, that implement individual pieces of camera mode functionality. In native code a ``CameraNode`` consists of a ``UObject`` class to allow the node to be configured in the editor, and a ``CameraNodeEvaluator`` that provides the implementation node within a more optimized run-time representation of the ``CameraRig`` tree. 

## Testing
* There are automation tests for the GameplayCameras system that can be run from the "Test Automation" window in the editor. Search for "System.Engine.GameplayCameras" in the Test Automation window.

## Dependencies
Major dependencies:
* EnhancedInput: For the "input" camera nodes that respond to user input directly. 
* StateTree: For ``StateTreeCameraDirector``
* MovieScene: Support for Sequencer.
* RewindDebugger: Rewind debugger support.

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <n2io/PersistentId.h>

namespace dna3 {

// The `n2io::ObjectType` tags dna3 owns; 0x00 is the invalid / unbound
// state. Core kinds run dense from 0x01 to `kCoreLast` and a dropped kind's
// code is reused (pre-1.0, no files in the wild); an extension declares its
// kinds in `kExtensionFirst..kExtensionLast`, the ceiling of the kinds a
// fragment assigns.
namespace objects {
constexpr n2io::ObjectType kCoreLast{0x27};
constexpr n2io::ObjectType kExtensionFirst{0x200};
constexpr n2io::ObjectType kExtensionLast{0x3FF};

constexpr n2io::ObjectType Invalid{0x00};
constexpr n2io::ObjectType Joint{0x01};
constexpr n2io::ObjectType Mesh{0x02};
constexpr n2io::ObjectType BlendShapeChannel{0x03};
constexpr n2io::ObjectType AnimatedMap{0x04};
constexpr n2io::ObjectType Expression{0x05};
constexpr n2io::ObjectType PSDDefinition{0x06};
constexpr n2io::ObjectType SplitJoint{0x07};
constexpr n2io::ObjectType SplitMap{0x08};
constexpr n2io::ObjectType Shader{0x09};
constexpr n2io::ObjectType TextureMapType{0x0A};
constexpr n2io::ObjectType TextureMap{0x0B};
constexpr n2io::ObjectType TextureMask{0x0C};
constexpr n2io::ObjectType RawControl{0x0D};
constexpr n2io::ObjectType PSDControl{0x0E};
constexpr n2io::ObjectType MLControl{0x0F};
constexpr n2io::ObjectType RBFControl{0x10};
constexpr n2io::ObjectType GUIControl{0x11};
constexpr n2io::ObjectType GUI{0x12};
constexpr n2io::ObjectType Twist{0x13};
constexpr n2io::ObjectType Swing{0x14};
constexpr n2io::ObjectType RBFSolver{0x15};
constexpr n2io::ObjectType RBFPose{0x16};
constexpr n2io::ObjectType MixRegion{0x17};
constexpr n2io::ObjectType MeshRegion{0x18};
// One ML operation graph (e.g. face vs body); its operations, of any
// MLOperationType, name it through their `mlGraphIds` cell.
constexpr n2io::ObjectType MLGraph{0x19};
// One region-affiliation set; each MixRegion carries its owning set's PID,
// so a fragment holds several independent partitionings of the same
// joints and vertices.
constexpr n2io::ObjectType MixRegionSet{0x1A};
constexpr n2io::ObjectType MLOperation{0x1B};
// The object an expression VALUE reference (function input, PSD
// definition role) names.
constexpr n2io::ObjectType ExpressionPhase{0x1C};
// A control a schema extension computes.
constexpr n2io::ObjectType ExtensionControl{0x1D};
constexpr n2io::ObjectType UVSet{0x1E};
// A node of the characterisation part forest.
constexpr n2io::ObjectType Part{0x1F};
// One concrete character: the parts it is made of, across the fragments of
// one database.
constexpr n2io::ObjectType Composition{0x20};
// One joint-behaviour delta group: its ordered input controls and, per LOD
// unit, a block of (joint, attribute) rows.
constexpr n2io::ObjectType DeltaGroup{0x21};
// One joint constraint: an entry writing the joint attributes it lists from
// the weighted blend of its target joints' transforms (TransformConstraint)
// or so that its aim vector points at its targets (DirectionConstraint).
constexpr n2io::ObjectType TransformConstraint{0x22};
constexpr n2io::ObjectType DirectionConstraint{0x23};
// An object whose data lives in an external source (a USD material).
constexpr n2io::ObjectType ExternalObject{0x24};
// A part-type list, and one type word and one role word a list defines.
constexpr n2io::ObjectType Vocabulary{0x25};
constexpr n2io::ObjectType PartType{0x26};
constexpr n2io::ObjectType PartRole{0x27};

static_assert(Invalid.value < kExtensionFirst.value && Joint.value < kExtensionFirst.value &&
                  Mesh.value < kExtensionFirst.value && BlendShapeChannel.value < kExtensionFirst.value &&
                  AnimatedMap.value < kExtensionFirst.value && Expression.value < kExtensionFirst.value &&
                  PSDDefinition.value < kExtensionFirst.value && SplitJoint.value < kExtensionFirst.value &&
                  SplitMap.value < kExtensionFirst.value && Shader.value < kExtensionFirst.value &&
                  TextureMapType.value < kExtensionFirst.value && TextureMap.value < kExtensionFirst.value &&
                  TextureMask.value < kExtensionFirst.value && RawControl.value < kExtensionFirst.value &&
                  MLControl.value < kExtensionFirst.value && RBFControl.value < kExtensionFirst.value &&
                  GUIControl.value < kExtensionFirst.value && GUI.value < kExtensionFirst.value &&
                  Twist.value < kExtensionFirst.value && Swing.value < kExtensionFirst.value &&
                  RBFSolver.value < kExtensionFirst.value && RBFPose.value < kExtensionFirst.value &&
                  MixRegion.value < kExtensionFirst.value && MeshRegion.value < kExtensionFirst.value &&
                  MixRegionSet.value < kExtensionFirst.value && PSDControl.value < kExtensionFirst.value &&
                  MLGraph.value < kExtensionFirst.value && MLOperation.value < kExtensionFirst.value &&
                  ExpressionPhase.value < kExtensionFirst.value && ExtensionControl.value < kExtensionFirst.value &&
                  UVSet.value < kExtensionFirst.value && Part.value < kExtensionFirst.value &&
                  Composition.value < kExtensionFirst.value && DeltaGroup.value < kExtensionFirst.value &&
                  TransformConstraint.value < kExtensionFirst.value && DirectionConstraint.value < kExtensionFirst.value &&
                  ExternalObject.value < kExtensionFirst.value && Vocabulary.value < kExtensionFirst.value &&
                  PartType.value < kExtensionFirst.value && PartRole.value < kExtensionFirst.value,
              "a core kind inside the extension range");
}  // namespace objects

}  // namespace dna3

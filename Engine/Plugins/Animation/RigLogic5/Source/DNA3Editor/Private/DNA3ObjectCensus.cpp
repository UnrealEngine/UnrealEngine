// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DNA3ObjectCensus.h"

#include "Containers/StringConv.h"

#include <dna3/DNA.h>
#include <dna3/Fragment.h>
#include <dna3/types/Objects.h>
#include <dna3algo/Objects.h>
#include <n2io/Unit.h>

namespace UE::DNA3Editor
{
	namespace Private
	{
		class FCountingObjectEnumerator final : public dna3algo::ObjectEnumerator
		{
		public:
			bool visit(n2io::PersistentId Id, const dna3algo::ObjectSlot& At) override
			{
				++Count;
				return true;
			}

			int32 Count = 0;
		};
	}

	TConstArrayView<FObjectTypeLabel> ObjectTypeLabels()
	{
		static const FObjectTypeLabel Labels[] = {
			{dna3::objects::Joint, TEXT("Joints")},
			{dna3::objects::Mesh, TEXT("Meshes")},
			{dna3::objects::BlendShapeChannel, TEXT("Blend shape channels")},
			{dna3::objects::AnimatedMap, TEXT("Animated maps")},
			{dna3::objects::Expression, TEXT("Expressions")},
			{dna3::objects::PSDDefinition, TEXT("PSD definitions")},
			{dna3::objects::SplitJoint, TEXT("Split joints")},
			{dna3::objects::SplitMap, TEXT("Split maps")},
			{dna3::objects::Shader, TEXT("Shaders")},
			{dna3::objects::TextureMapType, TEXT("Texture map types")},
			{dna3::objects::TextureMap, TEXT("Texture maps")},
			{dna3::objects::TextureMask, TEXT("Texture masks")},
			{dna3::objects::RawControl, TEXT("Raw controls")},
			{dna3::objects::PSDControl, TEXT("PSD controls")},
			{dna3::objects::MLControl, TEXT("ML controls")},
			{dna3::objects::RBFControl, TEXT("RBF controls")},
			{dna3::objects::GUIControl, TEXT("GUI controls")},
			{dna3::objects::GUI, TEXT("GUIs")},
			{dna3::objects::Twist, TEXT("Twists")},
			{dna3::objects::Swing, TEXT("Swings")},
			{dna3::objects::RBFSolver, TEXT("RBF solvers")},
			{dna3::objects::RBFPose, TEXT("RBF poses")},
			{dna3::objects::MixRegion, TEXT("Mix regions")},
			{dna3::objects::MeshRegion, TEXT("Mesh regions")},
			{dna3::objects::MLGraph, TEXT("ML graphs")},
			{dna3::objects::MixRegionSet, TEXT("Mix region sets")},
			{dna3::objects::MLOperation, TEXT("ML operations")},
			{dna3::objects::ExpressionPhase, TEXT("Expression phases")},
			{dna3::objects::ExtensionControl, TEXT("Extension controls")},
			{dna3::objects::UVSet, TEXT("UV sets")},
			{dna3::objects::Part, TEXT("Parts")},
			{dna3::objects::Composition, TEXT("Compositions")},
			{dna3::objects::DeltaGroup, TEXT("Delta groups")},
			{dna3::objects::TransformConstraint, TEXT("Transform constraints")},
			{dna3::objects::DirectionConstraint, TEXT("Aim constraints")},
			{dna3::objects::ExternalObject, TEXT("External objects")},
		};
		return Labels;
	}

	int32 CountDefinedObjects(const dna3::Fragment& Fragment, n2io::ObjectType Type)
	{
		Private::FCountingObjectEnumerator Enumerator;
		dna3algo::definedObjects(Fragment, Type, &Enumerator);
		return Enumerator.Count;
	}

	int32 CountDefinedObjects(const dna3::DNA& DNA, n2io::ObjectType Type)
	{
		int32 Total = 0;
		for (const dna3::Fragment* Fragment : DNA.fragments())
		{
			Total += CountDefinedObjects(*Fragment, Type);
		}
		return Total;
	}

	FUnitCensus CountResidentUnits(const dna3::Fragment& Fragment)
	{
		class FUnitEnumerator final : public n2io::Enumerator
		{
		public:
			bool visit(n2io::Unit Unit) override
			{
				++Census.Num;
				Census.Size += static_cast<int64>(Unit.size());
				return true;
			}

			FUnitCensus Census;
		};
		FUnitEnumerator Enumerator;
		Fragment.enumerate(&Enumerator);
		return Enumerator.Census;
	}

	FString TextOf(n2io::Buffer<const char> Text)
	{
		const int32 Length = static_cast<int32>(Text.length());
		if (Length == 0)
		{
			return FString();
		}
		const FUTF8ToTCHAR Converted(Text.data(), Length);
		return FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
	}
}

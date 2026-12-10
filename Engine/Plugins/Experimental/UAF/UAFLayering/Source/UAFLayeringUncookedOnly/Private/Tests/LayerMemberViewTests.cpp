// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "IPropertyRowGenerator.h"
#include "Layers/UAFLayer.h"
#include "Layers/UAFLayerDefaultBlendProvider.h"
#include "Layers/UAFMontageProvider.h"
#include "LayeringUncookedOnlyTypes.h"
#include "PropertyHandle.h"
#include "StructUtils/InstancedStruct.h"
#include "Tests/TestHarnessAdapter.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodes/UAFBlendLayerNode.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLayerMemberView.h"

namespace UE::UAF::Layering::Tests
{
	// Returns whether the layer's rows include the property named MemberName that Owner declares or inherits.
	static bool HasLayerRow(TNotNull<UUAFLayer*> Layer, TNotNull<const UStruct*> Owner, FName MemberName)
	{
		const FProperty* Property = Owner->FindPropertyByName(MemberName);
		if (!Property)
		{
			return false;
		}
		const TSharedRef<IPropertyRowGenerator> Generator = MakeLayerRowGenerator(Layer);
		return SLayerMemberView::FindPropertyInNodes(Generator->GetRootTreeNodes(), Property).IsValid();
	}

	// A montage layer whose custom input pose is a Blend Layer node.
	// The Blend Layer node declares its own BlendMask and BlendRotationSpace.
	static TInstancedStruct<FUAFLayerContentProviderBase> MakeContentWithBlendLayerNode()
	{
		TInstancedStruct<FUAFLayerContentProviderBase> Provider;
		Provider.InitializeAsScriptStruct(FUAFMontageProvider::StaticStruct());

		const FProperty* InputSourceProperty = FUAFMontageProvider::StaticStruct()->FindPropertyByName(TEXT("InputSource"));
		const FProperty* CustomInputPoseProperty = FUAFMontageProvider::StaticStruct()->FindPropertyByName(TEXT("CustomInputPose"));
		check(InputSourceProperty && CustomInputPoseProperty);

		*InputSourceProperty->ContainerPtrToValuePtr<EUAFLayerContentInputSource>(Provider.GetMutableMemory()) = EUAFLayerContentInputSource::Custom;
		CustomInputPoseProperty->ContainerPtrToValuePtr<FUAFAnimNodeDescEx>(Provider.GetMutableMemory())->SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFBlendLayerNodeDesc>());

		return Provider;
	}
}

TEST_CASE_NAMED(FUAFLayerMemberViewDefaultLayerTest, "Animation.UAF.Layering.LayerMemberView.DefaultLayerBindsBlendProviderMembers", "[EditorContext][EngineFilter]")
{
	using namespace UE::UAF::Layering::Tests;

	TStrongObjectPtr<UUAFLayer> Layer(NewObject<UUAFLayer>(GetTransientPackage()));
	const UStruct* BlendProvider = FUAFDefaultBlendProvider::StaticStruct();

	CHECK_MESSAGE(TEXT("The layer has a row for its blend provider's blend mask"),
		HasLayerRow(Layer.Get(), BlendProvider, GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, BlendMask)));
	CHECK_MESSAGE(TEXT("The layer has a row for its blend provider's rotation space"),
		HasLayerRow(Layer.Get(), BlendProvider, GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, BlendRotationSpace)));
}

TEST_CASE_NAMED(FUAFLayerMemberViewBlendLayerContentTest, "Animation.UAF.Layering.LayerMemberView.BlendLayerContentDoesNotCaptureBlendProviderMembers", "[EditorContext][EngineFilter]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Layering::Tests;

	TStrongObjectPtr<UUAFLayer> Layer(NewObject<UUAFLayer>(GetTransientPackage()));
	Layer->SetLayerContentProvider(MakeContentWithBlendLayerNode());
	const UStruct* BlendProvider = FUAFDefaultBlendProvider::StaticStruct();

	REQUIRE_MESSAGE(TEXT("The layer has a row for the blend mask of the Blend Layer node in its content"),
		HasLayerRow(Layer.Get(), FUAFBlendLayerNodeDesc::StaticStruct(), GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, BlendMask)));
	REQUIRE_MESSAGE(TEXT("The layer has a row for the rotation space of the Blend Layer node in its content"),
		HasLayerRow(Layer.Get(), FUAFBlendLayerNodeDesc::StaticStruct(), GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, BlendRotationSpace)));

	CHECK_MESSAGE(TEXT("The layer still has a row for its blend provider's blend mask"),
		HasLayerRow(Layer.Get(), BlendProvider, GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, BlendMask)));
	CHECK_MESSAGE(TEXT("The layer still has a row for its blend provider's rotation space"),
		HasLayerRow(Layer.Get(), BlendProvider, GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, BlendRotationSpace)));
}

#endif // WITH_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "BindableValue/UAFBindableTypes.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasParameterBindings.h"
#include "UAF/AnimNodes/UAFParameterizedAssetPlayerNode.h"
#include "UAFAssetParameterOverrideEditorTestUtils.h"
#include "Variables/UAFVariableScope.h"

namespace UE::UAF::AnimNode::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParameterizedAssetPlayer_RefreshMirrorsTheSignature, "Animation.AnimNext.Editor.ParameterizedAssetPlayer.RefreshMirrorsTheSignature", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FParameterizedAssetPlayer_RefreshMirrorsTheSignature::RunTest(const FString& InParameters)
	{
		using namespace AssetParameterOverride;

		UUAFAnimTree* Signature = FFixture::CreateAsset<UUAFAnimTree>(
			{
				{ TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
				{ TEXT("Hidden"), EPropertyBagPropertyType::Float, EUAFVariableScope::Internal },
			});

		FUAFParameterizedAssetPlayerNodeDesc Desc;
		TestNull(TEXT("Asset takes any object, such as a Chooser"), Desc.Asset.GetObjectClass());

		Desc.Signature = Signature;
		TestTrue(TEXT("The desc exposes its parameters"), FindParameterBindings(Desc) == &Desc.Parameters);
		TestTrue(TEXT("The first refresh changes the bag"), RefreshParameterBindings(Desc));
		TestEqual(TEXT("One entry per Parameter variable of the Signature"), Desc.Parameters.Bindings.GetNumPropertiesInBag(), 1);
		TestNotNull(TEXT("Speed has an entry"), Desc.Parameters.Bindings.FindPropertyDescByName(TEXT("Speed")));

		FTestValidationSink Sink;
		Desc.Validate(Sink);
		TestEqual(TEXT("A desc with a Signature does not warn"), Sink.Warnings.Num(), 0);

		Desc.Signature = nullptr;
		Desc.Validate(Sink);
		TestEqual(TEXT("A desc without a Signature warns"), Sink.Warnings.Num(), 1);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseInputActionReflection.h"

#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "Engine/EngineTypes.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/SourceProject/UploadedAtFNVersion.h"
#include "ULangUEUtils.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"
#include "VerseAssetsConfig.h"
#include "VerseAssetReflection.h"
#include "VerseInteropTypes.h"
#include "VerseVM/VVMVerseClass.h"

namespace verse
{

namespace InputActionReflection
{
	bool bEnableVerseInputActionAssetReflection = true;
	FAutoConsoleVariableRef CVarEnableVerseInputActionAssetReflection(
		TEXT("Valkyrie.EnableVerseInputActionAssetReflection"),
		bEnableVerseInputActionAssetReflection,
		TEXT("Reflect input action assets in the asset digest (true/false)")
	);

	bool bEnableVerseInputActionAssetReflectionModuleDependency = false;
	FAutoConsoleVariableRef CVarEnableVerseInputActionAssetReflectionModuleDependency(
		TEXT("Valkyrie.EnableVerseInputActionAssetReflectionModuleDependency"),
		bEnableVerseInputActionAssetReflectionModuleDependency,
		TEXT("Add the Verse.org/Input module as a dependency when reflecting the input action asset in the asset digest. (true/false)")
	);

	bool bEnableVerseInputActionMakeAssetCall = true;
	FAutoConsoleVariableRef CVarEnableVerseInputActionMakeAssetCall(
		TEXT("Valkyrie.EnableVerseInputActionMakeAssetCall"),
		bEnableVerseInputActionMakeAssetCall,
		TEXT("If true, then the Asset Reflection code for input_action types will call the (/Verse.org/Assets:)MakeAsset function directly, instead of constructing the object.")
	);

#if WITH_VERSE_COMPILER

	static const FString InputActionClass(TEXT("Assets_input_action"));

	InstancedReflection::InstancedReflection(const FString& AssetTypeName)
		: FInstancedAssetImpl(AssetTypeName)
	{
		bCanReflectWithoutSceneGraph = true;
	}

	bool InstancedReflection::CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const
	{
		if (bEnableVerseInputActionAssetReflection)
		{
			if (Input.bProjectRequiresInternalAPI)
			{
				return true;
			}
			else
			{
				if (const FVerseAssetConfig* FoundConfig = Input.AssetsConfig.GetAssetConfig(InputActionClass))
				{
					return FoundConfig->IsAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion);
				}
			}
		}

		return false;
	}


	void InstancedReflection::ReflectInstancedAsset(FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input, const FDefinition& Definition) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(verse::InputActionReflection::InstancedReflection::ReflectInstancedAsset);

		UInputAction* InputAction = Input.Asset.LoadObjectChecked<UInputAction>(TEXT("InputAction"));
		if (InputAction == nullptr)
		{
			return;
		}
		
		uLang::CUTF8String AssetName = FULangConversionUtils::FStringToULangStr(Definition.Name);

		uLang::CUTF8String ValueTypeName;

		auto Add3DValueTypes = [&]()
		{
			// The new version will generate 3D vectors for both 2d and 3d input actions
			ensure(InputAction->ValueType == EInputActionValueType::Axis3D || InputAction->ValueType == EInputActionValueType::Axis2D);
			ValueTypeName = uLang::CUTF8String("(/Verse.org/SpatialMath:)vector3");
			Output.UsingPaths.FindOrAdd("/Verse.org/SpatialMath");
			Output.DependencyPackages.FindOrAdd("VerseSpatialMath/VerseSpatialMath");	
		};
		
		switch (InputAction->ValueType)
		{
		case EInputActionValueType::Boolean:
			ValueTypeName = uLang::CUTF8String("logic");
			break;
		case EInputActionValueType::Axis1D:
			ValueTypeName = uLang::CUTF8String("float");
			break;
		case EInputActionValueType::Axis2D:
			// For the newer versions of verse input, we will treat all 2D actions as 3d, with a 0 in the Z value
			if (VerseFN::UploadedAtFNVersion::IfWithVerseInputUpgrade(Input.VerseUploadedAtFNVersion))
			{
				Add3DValueTypes();
			}
			// The old way was using the vector2 binding.
			else
			{
				ValueTypeName = uLang::CUTF8String("(/UnrealEngine.com/Temporary/UI:)vector2");
				Output.UsingPaths.FindOrAdd("/UnrealEngine.com/Temporary/UI");
				Output.DependencyPackages.FindOrAdd("EpicGamesTemporary/EpicGamesTemporary");	
			}
			break;
		case EInputActionValueType::Axis3D:
			Add3DValueTypes();
			break;
		default:
			uLang::CUTF8StringBuilder UnknownValueTypeStringBuilder;
			UnknownValueTypeStringBuilder.AppendFormat("\n%s<#>\n%sInput action %s has an unknown value type: %d\n\n", *Input.Indent, *Input.Indent[1], *AssetName, static_cast<int32>(InputAction->ValueType));
			UnknownValueTypeStringBuilder.Append("\n");
			Output.DigestNotes.Append(UnknownValueTypeStringBuilder);
			return;
		}

		uLang::CUTF8StringBuilder ClassStringBuilder;

		// We want to just call the "MakeAsset" function when generating manifest files for input actions.
		// This way you don't need to call it manually. If you just create the input_action "normally", then
		// the asset won't automatically be marked for replication and be useable, resulting in a verse runtime error.
		if (VerseFN::UploadedAtFNVersion::IfWithVerseInputUpgrade(Input.VerseUploadedAtFNVersion) && bEnableVerseInputActionMakeAssetCall)
		{
			ClassStringBuilder.AppendFormat("%s%s:input_action(%s) = (/Verse.org/Assets:)MakeAsset(input_action(%s), \"%s\")\n",
				*Input.Indent,
				Definition.GetNameAndAccessAsString(Input).AsCString(),
				*ValueTypeName,
				*ValueTypeName,
				TCHAR_TO_UTF8(*Input.Asset.GetObjectPathString()));
		}
		else
		{
			ClassStringBuilder.AppendFormat("%s%s:input_action(%s) = input_action(%s) { Path<override> := \"%s\" }\n",
				*Input.Indent,
				Definition.GetNameAndAccessAsString(Input).AsCString(),
				*ValueTypeName,
				*ValueTypeName,
				TCHAR_TO_UTF8(*Input.Asset.GetObjectPathString()));	
		}

		ClassStringBuilder.Append("\n");

		Output.Manifest.Append(ClassStringBuilder);

		// Add a dependency to the ControlInput verse module so that it automatically
		// gets added correctly when launching a session

		// It is unclear why we need this here at all, seeing as the input_action type
		// is not actually in the "Input" verse module, but the "assets" module... blerg!

		if (VerseFN::UploadedAtFNVersion::IfWithVerseInputUpgrade(Input.VerseUploadedAtFNVersion))
		{
			// Since we are no longer calling any functions within this VerseInput module, and the input_action type itself is
			// defined in the Verse.org/Assets module, we actually don't need to reference the new Verse.org/Input module here at all.
			// This is CVar'd just in case of some unforeseen thing that comes up with old published islands or something. 
			if (bEnableVerseInputActionAssetReflectionModuleDependency)
			{
				Output.DependencyPackages.FindOrAdd("VerseInput/VerseInput");
				Output.UsingPaths.FindOrAdd("/Verse.org/Input");
			}

			if (bEnableVerseInputActionMakeAssetCall)
			{
				Output.UsingPaths.FindOrAdd("/Verse.org/Assets");
			}
		}
		// The old input stuff required a call into the module to create the input_action asset, so this package dependency is required
		// for older islands
		else
		{
			Output.DependencyPackages.FindOrAdd("VerseInput/ControlInput_Deprecated");
			Output.UsingPaths.FindOrAdd("/UnrealEngine.com/ControlInput");	
		}
	}
		
	void InstancedReflection::QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(verse::InputActionReflection::InstancedReflection::QueryInstancedAsset);

		Output.PreloadAsset(Input.Asset.Data);
		Output.AddFragment(
			FDefinition{ .Name = Input.Asset.GetAssetName(ESuffix::None), .AccessLevel = Input.Asset.GetAccessLevel() },
			[this](FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input) {
				check(Input.Definitions.Num() == 1);
				const FDefinition& Definition = Input.Definitions[0];
				ReflectInstancedAsset(Output, Input, Definition);
			});
	}

	void InstancedReflection::AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
	{
		// @todo: Input actions need to be redirected (SOL-10338).
	}
#endif
}

}	// namespace verse

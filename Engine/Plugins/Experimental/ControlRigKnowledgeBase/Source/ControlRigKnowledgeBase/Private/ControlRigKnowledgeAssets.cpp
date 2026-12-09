// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ControlRigKnowledgeAssets.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ControlRigEditorAsset.h"
#include "ControlRigRuntimeAsset.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "RigVMCore/RigVMVariant.h"
#include "RigVMModel/RigVMPin.h"
#include "Rigs/RigModuleDefines.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/Class.h"

namespace UE::ControlRigKnowledgeBase::Assets
{
	namespace Private
	{
		const FName ControlRigTypeTagName(TEXT("ControlRigType"));
		const FName RigModuleSettingsTagName(TEXT("RigModuleSettings"));
		const FName AssetVariantTagName(TEXT("AssetVariant"));

		bool IsControlRigClass(const FAssetData& InAssetData)
		{
			// Resolving the class may look up a UObject, which is game-thread only; elsewhere the caller's class filter stands.
			if (!IsInGameThread())
			{
				return true;
			}
			// BH-RULE: Control Rig asset classes are native, so an unresolved class is a module that is not loaded, whose assets cannot load either; leaving them out is intended.
			const UClass* AssetClass = InAssetData.GetClass();
			return AssetClass
				&& (AssetClass->ImplementsInterface(UControlRigRuntimeAssetInterface::StaticClass())
					|| AssetClass->ImplementsInterface(UControlRigEditorAssetInterface::StaticClass()));
		}
	}

	TArray<FAssetData> GetControlRigAssets()
	{
		TArray<FAssetData> Result;
		IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		if (!AssetRegistry)
		{
			return Result;
		}

		FARFilter Filter;
		Filter.ClassPaths.Add(UControlRigEditorAssetInterface::StaticClass()->GetClassPathName());
		Filter.ClassPaths.Add(UControlRigRuntimeAssetInterface::StaticClass()->GetClassPathName());
		Filter.bRecursiveClasses = true;
		// BH-RULE: Enumerating loaded assets is game-thread only, so a build elsewhere lists what is saved; an unsaved asset joins on the asset-added event's invalidation.
		Filter.bIncludeOnlyOnDiskAssets = !IsInGameThread();

		TArray<FAssetData> Assets;
		AssetRegistry->GetAssets(Filter, Assets);
		for (FAssetData& Asset : Assets)
		{
			if (ReadControlRigType(Asset).IsSet() && !IsMarkedInvalid(Asset))
			{
				Result.Add(MoveTemp(Asset));
			}
		}
		return Result;
	}

	bool IsMarkedInvalid(const FAssetData& InAssetData)
	{
		const FString VariantText = InAssetData.GetTagValueRef<FString>(Private::AssetVariantTagName);
		if (VariantText.IsEmpty())
		{
			return false;
		}
		FRigVMVariant Variant;
		FRigVMPinDefaultValueImportErrorContext ErrorPipe;
		FRigVMVariant::StaticStruct()->ImportText(*VariantText, &Variant, nullptr, PPF_None, &ErrorPipe, FString());
		return Variant.Tags.ContainsByPredicate([](const FRigVMTag& InTag)
		{
			return InTag.bMarksSubjectAsInvalid;
		});
	}

	TOptional<EControlRigType> ReadControlRigType(const FAssetData& InAssetData)
	{
		if (!Private::IsControlRigClass(InAssetData))
		{
			return {};
		}

		// An asset saved before the tag existed is a graph rig: rig modules and modular rigs came later and always carry it.
		const FString TypeString = InAssetData.GetTagValueRef<FString>(Private::ControlRigTypeTagName);
		if (TypeString.IsEmpty())
		{
			return EControlRigType::IndependentRig;
		}
		const int64 Value = StaticEnum<EControlRigType>()->GetValueByName(*TypeString);
		if (Value == INDEX_NONE || Value >= static_cast<int64>(EControlRigType::MAX))
		{
			return {};
		}
		return static_cast<EControlRigType>(Value);
	}

	const TCHAR* RigTypeName(EControlRigType InType)
	{
		switch (InType)
		{
		case EControlRigType::RigModule:
			return TEXT("rig-module");
		case EControlRigType::ModularRig:
			return TEXT("modular-rig");
		default:
			return TEXT("independent-rig");
		}
	}

	bool ReadRigModuleSettings(const FAssetData& InAssetData, FRigModuleSettings& OutSettings)
	{
		const FString SettingsText = InAssetData.GetTagValueRef<FString>(Private::RigModuleSettingsTagName);
		if (SettingsText.IsEmpty())
		{
			return false;
		}
		// ImportText logs some parse errors below the context's warning threshold; its null return still reports them.
		FRigVMPinDefaultValueImportErrorContext ErrorPipe;
		const TCHAR* const ImportEnd = FRigModuleSettings::StaticStruct()->ImportText(*SettingsText, &OutSettings, nullptr, PPF_None, &ErrorPipe, FString());
		return ImportEnd != nullptr && ErrorPipe.NumErrors == 0;
	}

	void AddLowerCaseTags(const FString& InText, const FString& InDelimiters, TArray<FString>& OutTags)
	{
		FString Part;
		auto Flush = [&Part, &OutTags]()
		{
			Part.TrimStartAndEndInline();
			if (!Part.IsEmpty())
			{
				OutTags.Add(Part.ToLower());
			}
			Part.Reset();
		};

		for (const TCHAR Character : InText)
		{
			int32 DelimiterIndex = INDEX_NONE;
			if (InDelimiters.FindChar(Character, DelimiterIndex))
			{
				Flush();
			}
			else
			{
				Part.AppendChar(Character);
			}
		}
		Flush();
	}

	FString JsonObjectToString(const TSharedRef<FJsonObject>& InObject)
	{
		FString Result;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Result);
		FJsonSerializer::Serialize(InObject, Writer);
		return Result;
	}
}

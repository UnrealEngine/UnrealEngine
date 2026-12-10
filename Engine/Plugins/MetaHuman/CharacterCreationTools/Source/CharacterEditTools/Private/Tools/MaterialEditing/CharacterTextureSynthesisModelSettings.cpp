// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MaterialEditing/CharacterTextureSynthesisModelSettings.h"

#include "CharacterEditToolsLog.h"
#include "Containers/Set.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "TextureSynthesisConfig.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterTextureSynthesisModelSettings)

#define LOCTEXT_NAMESPACE "CharacterTextureSynthesisModelSettings"

namespace UE::CharacterEditTools::TextureSynthesisModelSettings::Private
{
	/** Model paths that did not load, so that the tool and the details panel do not retry them on every call. Game thread. */
	TSet<FSoftObjectPath>& GetFailedModelPaths()
	{
		check(IsInGameThread());
		static TSet<FSoftObjectPath> FailedPaths;
		return FailedPaths;
	}

	FText DescribeStruct(const UScriptStruct* InStruct)
	{
		return InStruct ? FText::FromString(InStruct->GetName()) : LOCTEXT("NoStruct", "nothing");
	}
}

const UTextureSynthesisConfig* FCharacterTextureSynthesisModelSettings::FindModel() const
{
	return Model.Get();
}

const UTextureSynthesisConfig* FCharacterTextureSynthesisModelSettings::FindModel(FString& OutError) const
{
	if (Model.IsNull())
	{
		OutError = TEXT("the texture synthesis settings name no model");
		return nullptr;
	}
	const UTextureSynthesisConfig* Found = FindModel();
	if (!Found)
	{
		OutError = FString::Printf(TEXT("the TS config asset %s does not load"), *Model.ToString());
	}
	return Found;
}

const UTextureSynthesisConfig* FCharacterTextureSynthesisModelSettings::LoadModel() const
{
	if (const UTextureSynthesisConfig* Loaded = Model.Get())
	{
		return Loaded;
	}
	if (Model.IsNull() || !IsInGameThread() || HasModelLoadFailed())
	{
		return nullptr;
	}

	const UTextureSynthesisConfig* Loaded = Model.LoadSynchronous();
	if (!Loaded)
	{
		UE::CharacterEditTools::TextureSynthesisModelSettings::Private::GetFailedModelPaths().Add(Model.ToSoftObjectPath());
	}
	return Loaded;
}

FString FCharacterTextureSynthesisModelSettings::GetInstalledModelVersion(FString& OutError) const
{
	check(IsInGameThread());
	LoadModel();
	const UTextureSynthesisConfig* Config = FindModel(OutError);
	return Config ? Config->GetInstalledModelVersion(FConstStructView(Options), OutError) : FString();
}

void FCharacterTextureSynthesisModelSettings::LoadModelAsync(TFunction<void(const UTextureSynthesisConfig*)> InOnLoaded) const
{
	check(IsInGameThread());
	if (!IsModelLoadPending())
	{
		InOnLoaded(FindModel());
		return;
	}

	const FSoftObjectPath Path = Model.ToSoftObjectPath();
	UE_LOGF(LogCharacterEditTools, Log, "Texture synthesis: loading the model %ls asynchronously", *Path.ToString());
	Path.LoadAsync(FLoadSoftObjectPathAsyncDelegate::CreateLambda([Path, OnLoaded = MoveTemp(InOnLoaded)](const FSoftObjectPath&, UObject* InLoaded)
	{
		const UTextureSynthesisConfig* Config = Cast<UTextureSynthesisConfig>(InLoaded);
		if (!Config)
		{
			UE::CharacterEditTools::TextureSynthesisModelSettings::Private::GetFailedModelPaths().Add(Path);
			UE_LOGF(LogCharacterEditTools, Warning, "Texture synthesis: the model %ls does not load%ls", *Path.ToString(),
				InLoaded ? TEXT(" as a TS config asset") : TEXT(""));
		}
		OnLoaded(Config);
	}));
}

bool FCharacterTextureSynthesisModelSettings::HasModelLoadFailed() const
{
	return !Model.IsNull() && UE::CharacterEditTools::TextureSynthesisModelSettings::Private::GetFailedModelPaths().Contains(Model.ToSoftObjectPath());
}

bool FCharacterTextureSynthesisModelSettings::IsModelLoadPending() const
{
	return !Model.IsNull() && !Model.Get() && !HasModelLoadFailed();
}

FBlake3Hash FCharacterTextureSynthesisModelSettings::HashSynthesisInputs() const
{
	// The proxy writes object references of the options as their paths and names as strings.
	TArray<uint8> Bytes;
	FMemoryWriter MemoryWriter(Bytes);
	FObjectAndNameAsStringProxyArchive Writer(MemoryWriter, /*bInLoadIfFindFails*/ false);
	const UTextureSynthesisConfig* Config = FindModel();
	FString ModelPath = Model.ToString();
	FString ModelVersion = Config ? Config->GetModelVersion() : FString();
	FString OptionsStruct = Options.GetScriptStruct() ? Options.GetScriptStruct()->GetPathName() : FString();
	Writer << ModelPath;
	Writer << ModelVersion;
	Writer << OptionsStruct;
	if (const UScriptStruct* OptionsType = Options.GetScriptStruct())
	{
		// Binary property serialization rather than raw memory, which would hash padding.
		OptionsType->SerializeBin(Writer, const_cast<uint8*>(Options.GetMemory()));
	}
	return FBlake3::HashBuffer(Bytes.GetData(), Bytes.Num());
}

bool FCharacterTextureSynthesisModelSettings::SyncOptions(const UTextureSynthesisConfig* InModel)
{
	const UScriptStruct* OptionsStruct = InModel ? InModel->GetOptionsStruct() : nullptr;
	if (!InModel || Options.GetScriptStruct() == OptionsStruct)
	{
		return false;
	}

	// Options of another kind mean nothing to this model, so they start from its defaults.
	Options.InitializeAs(OptionsStruct);
	return true;
}

void FCharacterTextureSynthesisModelSettings::Validate(FName InAppearanceName, TArray<FText>& OutErrors) const
{
	using namespace UE::CharacterEditTools::TextureSynthesisModelSettings::Private;

	const FText Appearance = FText::FromName(InAppearanceName);
	if (Model.IsNull())
	{
		OutErrors.Add(FText::Format(LOCTEXT("NoModel", "Appearance '{0}' uses texture synthesis but names no model: set Model to a TS config asset."), Appearance));
		return;
	}

	const UTextureSynthesisConfig* Config = LoadModel();
	if (!Config)
	{
		OutErrors.Add(FText::Format(LOCTEXT("ModelDoesNotLoad", "Appearance '{0}': the texture synthesis model {1} does not load."), Appearance,
			FText::FromString(Model.ToString())));
		return;
	}

	const UScriptStruct* OptionsStruct = Config->GetOptionsStruct();
	if (Options.GetScriptStruct() != OptionsStruct)
	{
		OutErrors.Add(FText::Format(LOCTEXT("WrongOptions", "Appearance '{0}': the model options are {1}, but the model {2} expects {3}."), Appearance,
			DescribeStruct(Options.GetScriptStruct()), FText::FromString(Config->GetPathName()), DescribeStruct(OptionsStruct)));
	}
}

#undef LOCTEXT_NAMESPACE

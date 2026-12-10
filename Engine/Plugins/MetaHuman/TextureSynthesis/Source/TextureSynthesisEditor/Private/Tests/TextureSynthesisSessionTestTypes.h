// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/ManualResetEvent.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "TextureSynthesisConfig.h"
#include "TextureSynthesisInputs.h"
#include "UObject/ObjectMacros.h"

#include <atomic>

#include "TextureSynthesisSessionTestTypes.generated.h"

class FTextureSynthesisSessionTestRequest;

/** The inputs of the session test model kind. */
USTRUCT()
struct FTextureSynthesisSessionTestInputs : public FTextureSynthesisInputsBase
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;
};

/** The options of the session test model kind. */
USTRUCT()
struct FTextureSynthesisSessionTestOptions
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Detail = 1;

	bool operator==(const FTextureSynthesisSessionTestOptions& InOther) const = default;
};

/**
 * What the session tests read back from the fake models of UTextureSynthesisSessionTestConfig and how they hold them.
 * Game thread, but for the load fields that the loading tasks use.
 */
struct FTextureSynthesisSessionTestControl
{
	/** Loads wait on their task for ReleaseLoads; set before the session starts the load. */
	bool bHoldLoads = false;

	/** Loads fail with LoadError. */
	std::atomic<bool> bFailLoads = false;

	/** Requests stay running until CompleteRequests. */
	bool bHoldRequests = false;

	/** Models created, one per session load that resolves its source. */
	int32 NumModels = 0;
	std::atomic<int32> NumLoads = 0;
	std::atomic<int32> NumLoadsEnded = 0;

	/** What the models were asked, in order: "set <x>", "update <x>" (x of the head's first position), "start <value>", "finish <value>". */
	TArray<FString> Events;

	/** Opens for every held load. */
	UE::FManualResetEvent LoadsReleased;

	/** The requests that are held, oldest first. */
	TArray<TWeakPtr<FTextureSynthesisSessionTestRequest>> HeldRequests;

	static constexpr const TCHAR* LoadError = TEXT("The session test model failed to load");

	void ReleaseLoads()
	{
		LoadsReleased.Notify();
	}

	/** Makes every held request done; returns how many there were. */
	int32 CompleteRequests();
};

/**
 * A model kind for the session tests, hidden from the class pickers: inputs FTextureSynthesisSessionTestInputs, options
 * FTextureSynthesisSessionTestOptions and the outputs ETextureSynthesisModelKindsTestOutput. Its model runs on the CPU
 * without a GPU, needs a head, reads session_model.txt from its source as its version ("session-<text>") and makes one
 * 1 x 1 image per output. Control, set by the test, holds and records it.
 */
UCLASS(Transient, HideDropdown, NotBlueprintable)
class UTextureSynthesisSessionTestConfig : public UTextureSynthesisConfig
{
	GENERATED_BODY()

public:
	using UTextureSynthesisConfig::GetOutputs;

	virtual const UScriptStruct* GetInputsStruct() const override;
	virtual const UScriptStruct* GetOptionsStruct() const override;
	virtual const UEnum* GetOutputsEnum() const override;
	virtual TArray<FTextureSynthesisOutputInfo> GetOutputs(FConstStructView Options) const override;
	virtual TSharedPtr<UE::TextureSynthesis::ITextureSynthesisModel> CreateModel() const override;

	/** Writes InText as session_model.txt into a new folder under the automation transient folder; returns the folder. */
	static FString WriteModelFolder(const FString& InName, const FString& InText);

	/** The file the fake model reads. */
	static const TCHAR* const ModelFile;

	TSharedPtr<FTextureSynthesisSessionTestControl> Control;

protected:
	virtual bool ValidateModel(const UE::TextureSynthesis::IResourceSource& Source, FString& OutModelVersion, FInstancedStruct& OutModelInfo, FString& OutError) const override;
	virtual void SetModelInfo(FConstStructView InModelInfo) override;
};

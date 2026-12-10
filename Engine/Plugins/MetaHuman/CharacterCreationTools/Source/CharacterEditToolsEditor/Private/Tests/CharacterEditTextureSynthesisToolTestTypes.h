// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/ManualResetEvent.h"
#include "Containers/Array.h"
#include "ImageCore.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "StylizedTextureSynthesisTypes.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "TextureSynthesis/CharacterTextureSynthesisState.h"
#include "TextureSynthesisConfig.h"
#include "TextureSynthesisInputs.h"
#include "TextureSynthesisTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPtr.h"

#include <atomic>

#include "CharacterEditTextureSynthesisToolTestTypes.generated.h"

class UCharacterMaterialEditConfig;

namespace UE::TextureSynthesis
{
	class FTextureRequestTask;
}

namespace UE::CharacterEditToolsEditor::TextureSynthesisToolTests
{
	class FFakeRequestTask;
	struct FFakeModelLog;
}

/** Texture synthesis inputs the way a model kind's module would define them; registered as a leaf value by the tests only. */
USTRUCT()
struct FCharacterEditTextureSynthesisToolTestInputs : public FTextureSynthesisInputsBase
{
	GENERATED_BODY()

	UPROPERTY()
	int32 SkinSlice = 50;

	UPROPERTY()
	float SkinU = 0.0f;

	UPROPERTY()
	float SkinV = 0.5f;

	UPROPERTY()
	int32 LipSlice = 50;

	UPROPERTY()
	float LipU = 0.5f;

	UPROPERTY()
	double LipV = 0.5;

	UPROPERTY()
	int32 FaceTextureIndex = 0;
};

/** Inputs of a model kind that reference objects, which the source keys hash by path. */
USTRUCT()
struct FCharacterEditTextureSynthesisToolObjectTestInputs : public FTextureSynthesisInputsBase
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UObject> Reference;

	UPROPERTY()
	TSoftObjectPtr<UObject> SoftReference;

	UPROPERTY()
	FName Label;
};

/** Model options that reference an object, which the settings hash hashes by path. */
USTRUCT()
struct FCharacterEditTextureSynthesisToolObjectTestOptions
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UObject> Reference;
};

/** Stands in for the host asset, which stores the texture synthesis state as a plain property. */
UCLASS(Transient)
class UCharacterEditTextureSynthesisToolTestAsset : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FCharacterTextureSynthesisState TextureSynthesisState;
};

/** Holds stylized inputs as a property of an object, so the picker widgets can edit them through a property handle. */
UCLASS(Transient)
class UCharacterTextureSynthesisInputsTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	FStylizedTextureSynthesisInputs Inputs;

	/** The change type of every edit, oldest first. */
	TArray<EPropertyChangeType::Type> ChangeTypes;

	/** Called after every edit; forwards it to the material edit tool as the material edit interactive tool does. */
	TFunction<void(bool /*bInteractive*/)> OnEdited;

	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override
	{
		Super::PostEditChangeProperty(InPropertyChangedEvent);
		ChangeTypes.Add(InPropertyChangedEvent.ChangeType);
		if (OnEdited)
		{
			OnEdited(InPropertyChangedEvent.ChangeType == EPropertyChangeType::Interactive);
		}
	}
};

/** A material edit property set the way FCharacterMaterialEditToolCustomization finds one: a config and the state. */
UCLASS(Transient)
class UCharacterTextureSynthesisInputsTestPropertySet : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<UCharacterMaterialEditConfig> MaterialEditConfig;

	UPROPERTY(EditAnywhere, Category = "Skin")
	FInstancedStruct State;

	/** Called after every edit, as UCharacterTextureSynthesisInputsTestObject::OnEdited. */
	TFunction<void(bool /*bInteractive*/)> OnEdited;

	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override
	{
		Super::PostEditChangeProperty(InPropertyChangedEvent);
		if (OnEdited)
		{
			OnEdited(InPropertyChangedEvent.ChangeType == EPropertyChangeType::Interactive);
		}
	}
};

/** The options of the test model kinds. */
USTRUCT()
struct FCharacterEditTextureSynthesisToolTestOptions
{
	GENERATED_BODY()

	/** Changes every pixel the fake model makes, as a model option changes the outputs. */
	UPROPERTY(EditAnywhere, Category = "Test")
	int32 Detail = 1;

	bool operator==(const FCharacterEditTextureSynthesisToolTestOptions& InOther) const = default;
};

/** A grouping struct of the property bag, so that an inputs property has a dot path. */
USTRUCT()
struct FCharacterEditTextureSynthesisToolTestGroup
{
	GENERATED_BODY()

	UPROPERTY()
	FCharacterEditTextureSynthesisToolTestInputs Nested;
};

/** The outputs of the first test model kind, which works like the stylized one: an albedo for a head. */
UENUM()
enum class ECharacterEditTextureSynthesisToolTestOutput : uint8
{
	Albedo UMETA(DisplayName = "Base Color"),
};

/** The inputs of the second test model kind, as a model without pickers would define them; edited by their property rows. */
USTRUCT()
struct FCharacterEditTextureSynthesisToolSecondTestInputs : public FTextureSynthesisInputsBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	int32 FaceTextureIndex = 0;

	UPROPERTY(EditAnywhere, Category = "Test")
	float Roughness = 0.5f;
};

/** The outputs of the second test model kind, which works like the realistic one: maps in a fixed UV layout, no head. */
UENUM()
enum class ECharacterEditTextureSynthesisToolSecondTestOutput : uint8
{
	Normal UMETA(DisplayName = "Normal Map"),
	Cavity UMETA(DisplayName = "Cavity Map"),
};

/**
 * A model kind for the tests: inputs FCharacterEditTextureSynthesisToolTestInputs, options FCharacterEditTextureSynthesisToolTestOptions,
 * the outputs ECharacterEditTextureSynthesisToolTestOutput, and a CPU model (FCharacterEditTextureSynthesisToolFakeModel) that needs a head
 * and no GPU, so it runs under -nullrhi. Its model files are any folder with a fake_model.txt, whose text is the model's version.
 * The model reports to, and is held by, the fake model log that is current when the session creates it (FFakeModelLog).
 */
UCLASS(Transient, HideDropdown, NotBlueprintable)
class UCharacterEditTextureSynthesisToolTestConfig : public UTextureSynthesisConfig
{
	GENERATED_BODY()

public:
	using UTextureSynthesisConfig::GetOutputs;

	virtual const UScriptStruct* GetInputsStruct() const override;
	virtual const UScriptStruct* GetOptionsStruct() const override;
	virtual const UEnum* GetOutputsEnum() const override;
	virtual TArray<FTextureSynthesisOutputInfo> GetOutputs(FConstStructView Options) const override;
	virtual TSharedPtr<UE::TextureSynthesis::ITextureSynthesisModel> CreateModel() const override;

	/** Imports a folder that holds fake_model.txt with InVersion, under the project's Saved folder. */
	bool ImportFakeModel(const FString& InVersion, FString& OutError);

	/** The file the fake model reads. */
	static const TCHAR* const ModelFile;

protected:
	virtual bool ValidateModel(const UE::TextureSynthesis::IResourceSource& Source, FString& OutModelVersion, FInstancedStruct& OutModelInfo, FString& OutError) const override;
	virtual void SetModelInfo(FConstStructView InModelInfo) override;

	/** Whether the models of this kind need a head. */
	virtual bool RequiresHeadMesh() const
	{
		return true;
	}

	/** Whether the models of this kind offer the stylized pickers (IStylizedTextureSynthesisModel). */
	virtual bool HasStylizedExtension() const
	{
		return false;
	}
};

/** The second test model kind: inputs FCharacterEditTextureSynthesisToolSecondTestInputs, outputs ECharacterEditTextureSynthesisToolSecondTestOutput, no head. */
UCLASS(Transient, HideDropdown, NotBlueprintable)
class UCharacterEditTextureSynthesisToolSecondTestConfig : public UCharacterEditTextureSynthesisToolTestConfig
{
	GENERATED_BODY()

public:
	virtual const UScriptStruct* GetInputsStruct() const override;
	virtual const UEnum* GetOutputsEnum() const override;

protected:
	virtual bool RequiresHeadMesh() const override
	{
		return false;
	}
};

/**
 * A test model kind whose inputs are the stylized model's (FStylizedTextureSynthesisInputs), so the material edit panel
 * draws them with the stylized rows; its fake model offers the stylized UI extension over gradients that stand in for
 * TS's picker slices.
 */
UCLASS(Transient, HideDropdown, NotBlueprintable)
class UCharacterEditTextureSynthesisToolStylizedTestConfig : public UCharacterEditTextureSynthesisToolTestConfig
{
	GENERATED_BODY()

public:
	virtual const UScriptStruct* GetInputsStruct() const override;

protected:
	virtual bool HasStylizedExtension() const override
	{
		return true;
	}
};

namespace UE::CharacterEditToolsEditor::TextureSynthesisToolTests
{
	/** The error of a fake model load that a test fails (FFakeModelLog::FailLoad). */
	inline constexpr const TCHAR* FakeLoadError = TEXT("The fake model failed to load");

	/** The error of a fake model request that a test fails (FFakeModelLog::FailRequest). */
	inline constexpr const TCHAR* FakeRequestError = TEXT("The fake model failed the request");

	/** The picker gradients of the fake stylized extension: the slice count, the face textures and the colors. */
	namespace FakeStylized
	{
		inline constexpr int32 NumSlices = 101;
		inline constexpr int32 NumFaceTextures = 153;

		/** A skin-like or lip-like gradient over the picker square; the slice shifts the blue. Stands in for TS's slices. */
		FColor MakePickerColor(UE::TextureSynthesis::EColorPicker InPicker, int32 InSlice, const FVector2f& InUV);

		/** The color the widgets show for a picker position: the picker color, encoded sRGB, as FLinearColor(FColor) reads it. */
		FLinearColor GetShownColor(UE::TextureSynthesis::EColorPicker InPicker, int32 InSlice, const FVector2f& InUV);
	}

	/**
	 * The fake model's image of InInputs: InSize BGRA8 pixels from the CRC of the inputs' bytes (seeded by the options'
	 * Detail when it is not 1), so that every input gets its own pixels. bInSolid fills it with its first pixel, so that
	 * a bake of it can be checked pixel by pixel.
	 */
	FImage MakeFakeImage(FConstStructView InInputs, bool bInSolid = false, int32 InDetail = 1, FIntPoint InSize = FIntPoint(8, 8));

	/** A load of a fake model that waits on its task until the test completes or fails it. */
	struct FHeldLoad
	{
		UE::FManualResetEvent Released;
		std::atomic<bool> bSucceed = true;
	};

	/**
	 * What the tests read back from fake models and how they hold them. Each test character has its own log, current
	 * while it lives (FScopedFakeModelLog); otherwise the process log (GetFakeModelLog) is current. A model reports to
	 * the log that was current when the session created it. Game thread, but for the atomic counters that loads write on
	 * their tasks.
	 */
	struct FFakeModelLog
	{
		/** Models created: one per session load that resolves its source, also when the session keeps its loaded model. */
		int32 NumModels = 0;
		std::atomic<int32> NumLoads = 0;
		/** Loads that ended, counted on the loading tasks. */
		std::atomic<int32> NumLoadsEnded = 0;
		/** Heads the models took: SetHeadMesh and UpdateHeadMesh. */
		int32 NumHeadMeshes = 0;
		int32 NumSetHeadMesh = 0;
		int32 NumUpdateHeadMesh = 0;
		/** Requests the models started. */
		int32 NumRequests = 0;
		/** The outputs of the latest request. */
		TArray<FName> LastRequestedOutputs;
		int32 NumSliceImages = 0;
		int32 NumPickerColors = 0;

		/** Loads end at once; when false each one waits on its task for CompleteLoad or FailLoad. */
		bool bAutoLoad = true;

		/** Requests are done at once; when false each one waits for CompleteRequest or FailRequest. */
		bool bAutoComplete = true;

		/** Make images of one color (MakeFakeImage), so a bake of them can be checked pixel by pixel. */
		bool bSolidImages = false;

		/** The size of the images the models make. */
		FIntPoint ImageSize = FIntPoint(8, 8);

		/** Makes StartTextureSynthesisRequestAsync fail, as a model that refuses a request after the session's own checks. */
		bool bRefuseRequests = false;

		/**
		 * A request for GPU outputs (StartGPUResidentRequestAsync) gives its images as GPU images, as a model that makes them
		 * on the GPU does; needs an RHI that renders. Otherwise every result is on the CPU.
		 */
		bool bGPUOutputs = false;

		/** Requests that gave GPU images. */
		int32 NumGPUResults = 0;

		/** Seconds a request runs on a task before it is done; 0 for a request that is done at once. */
		float RequestSeconds = 0.0f;

		/** Seconds a fake model's Load takes on its task, so that a test can act while it runs. */
		float LoadSeconds = 0.0f;

		/** The latest request a fake model started. */
		TWeakPtr<UE::TextureSynthesis::FTextureRequestTask> LastRequest;

		/** The loads and requests that wait for the test, oldest first; finished ones are skipped. */
		TArray<TWeakPtr<FHeldLoad, ESPMode::ThreadSafe>> HeldLoads;
		TArray<TWeakPtr<FFakeRequestTask>> HeldRequests;

		/** Ends the oldest held load: the model loads. False when no load is held. */
		bool CompleteLoad();

		/** Ends the oldest held load with FakeLoadError. False when no load is held. */
		bool FailLoad();

		/** Whether a load waits for the test. */
		bool IsLoadHeld() const;

		/** Makes the oldest held request done with its images. False when no request is held. */
		bool CompleteRequest();

		/** Makes the oldest held request done with FakeRequestError. False when no request is held. */
		bool FailRequest();

		/** The requests that wait for the test. */
		int32 GetNumHeldRequests() const;

		/** Fails every held load and completes every held request, so that no task waits once the test ends. */
		void ReleaseAll();
	};

	/** The process log, current when no test character's log is. */
	FFakeModelLog& GetFakeModelLog();

	/** The log a fake model created now reports to. */
	TSharedRef<FFakeModelLog> GetCurrentFakeModelLog();

	/** Makes a log current for its lifetime; the earlier one is current again afterwards. */
	class FScopedFakeModelLog
	{
	public:
		explicit FScopedFakeModelLog(TSharedRef<FFakeModelLog> InLog);
		~FScopedFakeModelLog();

		UE_NONCOPYABLE(FScopedFakeModelLog)

	private:
		TSharedPtr<FFakeModelLog> Previous;
	};
}

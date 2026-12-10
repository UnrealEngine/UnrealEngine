// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CharacterEditTextureSynthesisToolTestTypes.h"

#include "HAL/PlatformProcess.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "ResourceSource.h"
#include "Serialization/MemoryWriter.h"
#include "Tasks/Task.h"
#include "Tests/TextureSynthesisTestHooks.h"
#include "TextureModel.h"
#include "TextureSynthesisGPUImage.h"
#include "TextureSynthesisModel.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditTextureSynthesisToolTestTypes)

namespace UE::CharacterEditToolsEditor::TextureSynthesisToolTests
{
	namespace FakeModelPrivate
	{
		TSharedRef<FFakeModelLog>& GetProcessLog()
		{
			static TSharedRef<FFakeModelLog> Log = MakeShared<FFakeModelLog>();
			return Log;
		}

		TSharedPtr<FFakeModelLog>& GetCurrentLog()
		{
			static TSharedPtr<FFakeModelLog> Log;
			return Log;
		}
	}

	FFakeModelLog& GetFakeModelLog()
	{
		return *FakeModelPrivate::GetProcessLog();
	}

	TSharedRef<FFakeModelLog> GetCurrentFakeModelLog()
	{
		const TSharedPtr<FFakeModelLog>& Current = FakeModelPrivate::GetCurrentLog();
		return Current.IsValid() ? Current.ToSharedRef() : FakeModelPrivate::GetProcessLog();
	}

	FScopedFakeModelLog::FScopedFakeModelLog(TSharedRef<FFakeModelLog> InLog)
		: Previous(FakeModelPrivate::GetCurrentLog())
	{
		FakeModelPrivate::GetCurrentLog() = InLog;
	}

	FScopedFakeModelLog::~FScopedFakeModelLog()
	{
		FakeModelPrivate::GetCurrentLog() = Previous;
	}

	FColor FakeStylized::MakePickerColor(UE::TextureSynthesis::EColorPicker InPicker, int32 InSlice, const FVector2f& InUV)
	{
		const float SliceAlpha = static_cast<float>(InSlice) / (NumSlices - 1);
		// Blue is the slice over the whole range, 2.55 levels a slice, so GetPickerPosition finds the slice of a color.
		const FLinearColor Color = InPicker == UE::TextureSynthesis::EColorPicker::SkinTone
			? FLinearColor(0.35f + 0.6f * InUV.X, 0.2f + 0.5f * InUV.Y, SliceAlpha)
			: FLinearColor(0.4f + 0.55f * InUV.X, 0.1f + 0.3f * InUV.Y, SliceAlpha);
		return Color.QuantizeRound();
	}

	FLinearColor FakeStylized::GetShownColor(UE::TextureSynthesis::EColorPicker InPicker, int32 InSlice, const FVector2f& InUV)
	{
		return FLinearColor(MakePickerColor(InPicker, InSlice, InUV));
	}

	FImage MakeFakeImage(FConstStructView InInputs, bool bInSolid, int32 InDetail, FIntPoint InSize)
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		InInputs.GetScriptStruct()->SerializeBin(Writer, const_cast<uint8*>(InInputs.GetMemory()));
		// Detail 1, the options' default, leaves the CRC unseeded.
		const uint32 Crc = FCrc::MemCrc32(Bytes.GetData(), Bytes.Num(), static_cast<uint32>(InDetail - 1));

		FImage Image(InSize.X, InSize.Y, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		TArrayView64<FColor> Pixels = Image.AsBGRA8();
		for (int64 Index = 0; Index < Pixels.Num(); ++Index)
		{
			const uint32 Value = Crc ^ static_cast<uint32>(Index * 2654435761u);
			Pixels[Index] = FColor(Value & 0xff, (Value >> 8) & 0xff, (Value >> 16) & 0xff, 255);
		}
		if (bInSolid)
		{
			const FColor Color = Pixels[0];
			for (FColor& Pixel : Pixels)
			{
				Pixel = Color;
			}
		}
		return Image;
	}

	/** The kind tag of FFakeRequestTask. Not const, so that the linker cannot fold it with another kind's tag. */
	uint8 FakeRequestKind = 0;

	/**
	 * The fake model's request: its images are made at the start, so it is done at once, unless FFakeModelLog::RequestSeconds
	 * makes it wait on a task first, or it is held until the test completes or fails it.
	 */
	class FFakeRequestTask final : public UE::TextureSynthesis::FTextureRequestTask
	{
	public:
		FFakeRequestTask()
			: FTextureRequestTask(&FakeRequestKind)
		{
		}

		virtual bool IsDone() const override
		{
			return !bHeld && (!Task.IsValid() || Task.IsCompleted());
		}

		/** A held request that is waited for (a shutdown) ends as if the test completed it. */
		virtual void Wait() const override
		{
			bHeld = false;
			if (Task.IsValid())
			{
				Task.Wait();
			}
		}

		virtual double GetStartGameThreadSeconds() const override
		{
			return 0.0;
		}

		const void* Owner = nullptr;
		/** Started by StartGPUResidentRequestAsync while the log's bGPUOutputs was set. */
		bool bGPUResident = false;
		TMap<FName, FImage> Images;
		FString Error;
		bool bFinished = false;
		mutable bool bHeld = false;
		UE::Tasks::FTask Task;
	};

	bool FFakeModelLog::CompleteLoad()
	{
		while (!HeldLoads.IsEmpty())
		{
			const TSharedPtr<FHeldLoad, ESPMode::ThreadSafe> Held = HeldLoads[0].Pin();
			HeldLoads.RemoveAt(0);
			if (Held.IsValid() && !Held->Released.IsNotified())
			{
				Held->bSucceed = true;
				Held->Released.Notify();
				return true;
			}
		}
		return false;
	}

	bool FFakeModelLog::FailLoad()
	{
		while (!HeldLoads.IsEmpty())
		{
			const TSharedPtr<FHeldLoad, ESPMode::ThreadSafe> Held = HeldLoads[0].Pin();
			HeldLoads.RemoveAt(0);
			if (Held.IsValid() && !Held->Released.IsNotified())
			{
				Held->bSucceed = false;
				Held->Released.Notify();
				return true;
			}
		}
		return false;
	}

	bool FFakeModelLog::IsLoadHeld() const
	{
		return HeldLoads.ContainsByPredicate([](const TWeakPtr<FHeldLoad, ESPMode::ThreadSafe>& InHeld)
		{
			const TSharedPtr<FHeldLoad, ESPMode::ThreadSafe> Held = InHeld.Pin();
			return Held.IsValid() && !Held->Released.IsNotified();
		});
	}

	bool FFakeModelLog::CompleteRequest()
	{
		while (!HeldRequests.IsEmpty())
		{
			const TSharedPtr<FFakeRequestTask> Held = HeldRequests[0].Pin();
			HeldRequests.RemoveAt(0);
			if (Held.IsValid() && Held->bHeld)
			{
				Held->bHeld = false;
				return true;
			}
		}
		return false;
	}

	bool FFakeModelLog::FailRequest()
	{
		while (!HeldRequests.IsEmpty())
		{
			const TSharedPtr<FFakeRequestTask> Held = HeldRequests[0].Pin();
			HeldRequests.RemoveAt(0);
			if (Held.IsValid() && Held->bHeld)
			{
				Held->Images.Reset();
				Held->Error = FakeRequestError;
				Held->bHeld = false;
				return true;
			}
		}
		return false;
	}

	int32 FFakeModelLog::GetNumHeldRequests() const
	{
		int32 Num = 0;
		for (const TWeakPtr<FFakeRequestTask>& Request : HeldRequests)
		{
			const TSharedPtr<FFakeRequestTask> Held = Request.Pin();
			Num += Held.IsValid() && Held->bHeld ? 1 : 0;
		}
		return Num;
	}

	void FFakeModelLog::ReleaseAll()
	{
		while (FailLoad())
		{
		}
		while (CompleteRequest())
		{
		}
	}

	/**
	 * A texture synthesis model on the CPU, for the test model kinds: it loads fake_model.txt from its source and makes one
	 * image per output of FFakeModelLog::ImageSize from the bytes of the inputs (MakeFakeImage); the first output's is
	 * MakeFakeImage's, the others differ by their name. It may wait for the test in its load and requests (FFakeModelLog), and offers the
	 * stylized pickers for the stylized test kind.
	 */
	class FCharacterEditTextureSynthesisToolFakeModel final : public UE::TextureSynthesis::ITextureSynthesisModel, public UE::TextureSynthesis::IStylizedTextureSynthesisModel
	{
	public:
		FCharacterEditTextureSynthesisToolFakeModel(const UScriptStruct* InInputsStruct, TArray<FTextureSynthesisOutputInfo> InOutputs, bool bInRequiresHeadMesh,
			bool bInStylized)
			: Log(GetCurrentFakeModelLog())
			, InputsStruct(InInputsStruct)
			, Outputs(MoveTemp(InOutputs))
			, bRequiresHead(bInRequiresHeadMesh)
			, bStylized(bInStylized)
		{
			++Log->NumModels;
			// Held from its creation, so that the test can end the load before its task runs.
			if (!Log->bAutoLoad)
			{
				HeldLoad = MakeShared<FHeldLoad, ESPMode::ThreadSafe>();
				Log->HeldLoads.Add(HeldLoad);
			}
		}

		virtual ~FCharacterEditTextureSynthesisToolFakeModel() override
		{
			// A model released before its load ran: nothing waits for the hold.
			if (HeldLoad.IsValid())
			{
				HeldLoad->bSucceed = false;
				HeldLoad->Released.Notify();
			}
		}

		//~Begin ITextureSynthesisModel interface
		virtual bool Load(TSharedPtr<const UE::TextureSynthesis::IResourceSource> Source, FConstStructView Options, FString& OutError) override
		{
			Version.Reset();
			++Log->NumLoads;
			ON_SCOPE_EXIT
			{
				++Log->NumLoadsEnded;
			};
			if (const float Seconds = Log->LoadSeconds; Seconds > 0.0f)
			{
				FPlatformProcess::Sleep(Seconds);
			}
			if (HeldLoad.IsValid())
			{
				HeldLoad->Released.Wait();
				if (!HeldLoad->bSucceed)
				{
					OutError = FakeLoadError;
					return false;
				}
			}
			if (Options.IsValid() && !Options.GetPtr<const FCharacterEditTextureSynthesisToolTestOptions>())
			{
				OutError = TEXT("The fake model takes FCharacterEditTextureSynthesisToolTestOptions options.");
				return false;
			}
			Detail = Options.IsValid() ? Options.Get<const FCharacterEditTextureSynthesisToolTestOptions>().Detail : 1;
			return Source.IsValid() && ReadContentVersion(Source.ToSharedRef(), Version, OutError);
		}

		virtual bool SetHeadMesh(const UE::TextureSynthesis::FHeadMeshView& Mesh, FString& OutError) override
		{
			++Log->NumHeadMeshes;
			++Log->NumSetHeadMesh;
			return true;
		}

		virtual bool UpdateHeadMesh(const UE::TextureSynthesis::FHeadMeshView& Mesh, FString& OutError) override
		{
			++Log->NumHeadMeshes;
			++Log->NumUpdateHeadMesh;
			return true;
		}

		virtual TSharedPtr<UE::TextureSynthesis::FTextureRequestTask> StartTextureSynthesisRequestAsync(
			FConstStructView Inputs,
			TConstArrayView<FName> InOutputs,
			FString& OutError) override
		{
			if (Log->bRefuseRequests)
			{
				OutError = TEXT("The fake model refuses requests.");
				return nullptr;
			}
			if (!IsValid() || Inputs.GetScriptStruct() != InputsStruct)
			{
				OutError = TEXT("The fake model is not loaded or got other inputs.");
				return nullptr;
			}

			const TSharedRef<FFakeRequestTask> Task = MakeShared<FFakeRequestTask>();
			Task->Owner = this;
			for (const FName Output : InOutputs)
			{
				const FTextureSynthesisOutputInfo* Info = Outputs.FindByPredicate([Output](const FTextureSynthesisOutputInfo& InInfo) { return InInfo.Name == Output; });
				if (!Info)
				{
					OutError = FString::Printf(TEXT("The fake model has no output '%s'."), *Output.ToString());
					return nullptr;
				}
				FImage Image = MakeFakeImage(Inputs, Log->bSolidImages, Detail, Log->ImageSize);
				Image.GammaSpace = Info->GammaSpace;
				if (Output != InOutputs[0])
				{
					for (FColor& Pixel : Image.AsBGRA8())
					{
						Pixel.B ^= static_cast<uint8>(GetTypeHash(Output));
					}
				}
				Task->Images.Add(Output, MoveTemp(Image));
			}
			if (const float Seconds = Log->RequestSeconds; Seconds > 0.0f)
			{
				Task->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Seconds]()
				{
					FPlatformProcess::Sleep(Seconds);
				}, LowLevelTasks::ETaskPriority::BackgroundNormal);
			}
			if (!Log->bAutoComplete)
			{
				Task->bHeld = true;
				Log->HeldRequests.Add(Task);
			}
			++Log->NumRequests;
			Log->LastRequestedOutputs = TArray<FName>(InOutputs);
			Log->LastRequest = Task;
			return Task;
		}

		virtual bool FinishRequest(UE::TextureSynthesis::FTextureRequestTask& Task, TMap<FName, FImage>& OutImages, FString& OutError) override
		{
			if (!Task.IsOfKind(&FakeRequestKind) || static_cast<FFakeRequestTask&>(Task).Owner != this || static_cast<FFakeRequestTask&>(Task).bFinished)
			{
				OutError = TEXT("The request is not an unfinished request of this fake model.");
				return false;
			}
			FFakeRequestTask& FakeTask = static_cast<FFakeRequestTask&>(Task);
			FakeTask.bFinished = true;
			if (!FakeTask.Error.IsEmpty())
			{
				OutError = FakeTask.Error;
				return false;
			}
			OutImages = MoveTemp(FakeTask.Images);
			return true;
		}

		virtual TSharedPtr<UE::TextureSynthesis::FTextureRequestTask> StartGPUResidentRequestAsync(FConstStructView Inputs, TConstArrayView<FName> InOutputs,
			FString& OutError) override
		{
			const TSharedPtr<UE::TextureSynthesis::FTextureRequestTask> Task = StartTextureSynthesisRequestAsync(Inputs, InOutputs, OutError);
			if (Task.IsValid())
			{
				static_cast<FFakeRequestTask&>(*Task).bGPUResident = Log->bGPUOutputs;
			}
			return Task;
		}

		virtual bool FinishGPUResidentRequest(UE::TextureSynthesis::FTextureRequestTask& Task, TMap<FName, FImage>& OutImages,
			TMap<FName, TSharedRef<const UE::TextureSynthesis::FTextureSynthesisGPUImage>>& OutGPUImages, FString& OutError) override
		{
			OutGPUImages.Reset();
			const bool bGPUResident = Task.IsOfKind(&FakeRequestKind) && static_cast<FFakeRequestTask&>(Task).bGPUResident;
			if (!FinishRequest(Task, OutImages, OutError))
			{
				return false;
			}
			if (!bGPUResident)
			{
				return true;
			}
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
			for (auto It = OutImages.CreateIterator(); It; ++It)
			{
				if (const TSharedPtr<const UE::TextureSynthesis::FTextureSynthesisGPUImage> GPUImage = UE::TextureSynthesis::Tests::MakeGPUImageForTests(It.Value()))
				{
					OutGPUImages.Add(It.Key(), GPUImage.ToSharedRef());
					It.RemoveCurrent();
				}
			}
			Log->NumGPUResults += OutGPUImages.IsEmpty() ? 0 : 1;
#endif
			return true;
		}

		virtual FString GetModelVersion() const override
		{
			return Version;
		}

		virtual bool ReadContentVersion(const TSharedRef<const UE::TextureSynthesis::IResourceSource>& Source, FString& OutVersion, FString& OutError) const override
		{
			FString Text;
			if (!UE::TextureSynthesis::ReadResourceText(*Source, UCharacterEditTextureSynthesisToolTestConfig::ModelFile, Text, OutError))
			{
				return false;
			}
			OutVersion = FString::Printf(TEXT("fake-%s"), *Text.TrimStartAndEnd());
			return true;
		}

		virtual bool RequiresHeadMesh() const override
		{
			return bRequiresHead;
		}

		virtual bool RequiresRendering() const override
		{
			return false;
		}

		virtual bool IsValid() const override
		{
			return !Version.IsEmpty();
		}
		//~End ITextureSynthesisModel interface

		//~Begin IStylizedTextureSynthesisModel interface
		virtual int32 GetNumPickerSlices() const override
		{
			return FakeStylized::NumSlices;
		}

		virtual double GetPickerSliceTint(UE::TextureSynthesis::EColorPicker InPicker, int32 InSlice) const override
		{
			// The texture synthesis Tint of a slice.
			return -30.0 + 0.6 * InSlice;
		}

		virtual int32 GetPickerSliceForTint(UE::TextureSynthesis::EColorPicker InPicker, double InTint) const override
		{
			return FMath::Clamp(FMath::RoundToInt32((InTint + 30.0) / 0.6), 0, FakeStylized::NumSlices - 1);
		}

		virtual bool GetPickerSet(UE::TextureSynthesis::EColorPicker InPicker, int32 InSize, UE::TextureSynthesis::FColorPickerSet& OutSet, FString& OutError) const override
		{
			OutError = TEXT("The fake stylized model makes no picker sets");
			return false;
		}

		/** A 64 x 64 image of the gradient, whatever the size asked for. */
		virtual bool GetPickerSlice(UE::TextureSynthesis::EColorPicker InPicker, int32 InSlice, int32 InSize, FImage& OutImage, FString& OutError) const override
		{
			if (InSlice < 0 || InSlice >= FakeStylized::NumSlices)
			{
				OutError = FString::Printf(TEXT("No slice %d"), InSlice);
				return false;
			}

			++Log->NumSliceImages;
			constexpr int32 Size = 64;
			OutImage.Init(Size, Size, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
			TArrayView64<FColor> Pixels = OutImage.AsBGRA8();
			for (int32 Row = 0; Row < Size; ++Row)
			{
				for (int32 Column = 0; Column < Size; ++Column)
				{
					// Row 0 is the top edge, where V is 1: the picker's V points up.
					const FVector2f UV((Column + 0.5f) / Size, 1.0f - (Row + 0.5f) / Size);
					Pixels[Row * Size + Column] = FakeStylized::MakePickerColor(InPicker, InSlice, UV);
				}
			}
			return true;
		}

		virtual bool GetPickerColor(UE::TextureSynthesis::EColorPicker InPicker, int32 InSlice, double InX, double InY, FColor& OutColor, FString& OutError) const override
		{
			++Log->NumPickerColors;
			OutColor = FakeStylized::MakePickerColor(InPicker, InSlice, FVector2f(static_cast<float>(InX), static_cast<float>(InY)));
			return true;
		}

		/** Inverts the gradient: R gives U, G gives V and B the slice, each clamped to the picker. */
		virtual bool GetPickerPosition(UE::TextureSynthesis::EColorPicker InPicker, const FColor& InColor, UE::TextureSynthesis::FPickerPosition& OutPosition, FString& OutError) const override
		{
			const bool bSkin = InPicker == UE::TextureSynthesis::EColorPicker::SkinTone;
			// MakePickerColor quantizes without gamma, so the bytes over 255 are the gradient values.
			const FLinearColor Color = InColor.ReinterpretAsLinear();
			const double U = (Color.R - (bSkin ? 0.35 : 0.4)) / (bSkin ? 0.6 : 0.55);
			const double V = (Color.G - (bSkin ? 0.2 : 0.1)) / (bSkin ? 0.5 : 0.3);
			const double SliceAlpha = Color.B;
			OutPosition.SliceIndex = FMath::Clamp(FMath::RoundToInt32(SliceAlpha * (FakeStylized::NumSlices - 1)), 0, FakeStylized::NumSlices - 1);
			OutPosition.X = FMath::Clamp(U, 0.0, 1.0);
			OutPosition.Y = FMath::Clamp(V, 0.0, 1.0);
			OutPosition.Color = FakeStylized::MakePickerColor(InPicker, OutPosition.SliceIndex, FVector2f(static_cast<float>(OutPosition.X), static_cast<float>(OutPosition.Y)));
			OutPosition.bExact = OutPosition.Color.R == InColor.R && OutPosition.Color.G == InColor.G && OutPosition.Color.B == InColor.B;
			return true;
		}

		virtual int32 GetNumCharacters() const override
		{
			return FakeStylized::NumFaceTextures;
		}

		virtual FString GetCharacterName(int32 InFaceTextureIndex) const override
		{
			return FString::Printf(TEXT("chr_%04d"), InFaceTextureIndex + 1);
		}
		//~End IStylizedTextureSynthesisModel interface

	protected:
		virtual const void* FindExtension(FName InExtensionName) const override
		{
			return bStylized && InExtensionName == IStylizedTextureSynthesisModel::GetExtensionName() ? static_cast<const IStylizedTextureSynthesisModel*>(this) : nullptr;
		}

	private:
		/** The log that was current at the model's creation; the picker queries count in it too. */
		TSharedRef<FFakeModelLog> Log;
		TSharedPtr<FHeldLoad, ESPMode::ThreadSafe> HeldLoad;
		const UScriptStruct* InputsStruct = nullptr;
		TArray<FTextureSynthesisOutputInfo> Outputs;
		bool bRequiresHead = true;
		bool bStylized = false;
		int32 Detail = 1;
		FString Version;
	};
}

const TCHAR* const UCharacterEditTextureSynthesisToolTestConfig::ModelFile = TEXT("fake_model.txt");

const UScriptStruct* UCharacterEditTextureSynthesisToolTestConfig::GetInputsStruct() const
{
	return FCharacterEditTextureSynthesisToolTestInputs::StaticStruct();
}

const UScriptStruct* UCharacterEditTextureSynthesisToolTestConfig::GetOptionsStruct() const
{
	return FCharacterEditTextureSynthesisToolTestOptions::StaticStruct();
}

const UEnum* UCharacterEditTextureSynthesisToolTestConfig::GetOutputsEnum() const
{
	return StaticEnum<ECharacterEditTextureSynthesisToolTestOutput>();
}

TArray<FTextureSynthesisOutputInfo> UCharacterEditTextureSynthesisToolTestConfig::GetOutputs(FConstStructView Options) const
{
	// As a realistic model's maps: the normal and the cavity are linear, the colors sRGB.
	TArray<FTextureSynthesisOutputInfo> Infos;
	for (const FName Name : GetOutputNames())
	{
		FTextureSynthesisOutputInfo& Info = Infos.AddDefaulted_GetRef();
		Info.Name = Name;
		Info.Size = FIntPoint(8, 8);
		Info.Usage = Name == TEXT("Normal") ? ETextureSynthesisOutputUsage::Normal : (Name == TEXT("Cavity") ? ETextureSynthesisOutputUsage::Mask : ETextureSynthesisOutputUsage::Color);
		Info.GammaSpace = Info.Usage == ETextureSynthesisOutputUsage::Color ? EGammaSpace::sRGB : EGammaSpace::Linear;
	}
	return Infos;
}

TSharedPtr<UE::TextureSynthesis::ITextureSynthesisModel> UCharacterEditTextureSynthesisToolTestConfig::CreateModel() const
{
	return MakeShared<UE::CharacterEditToolsEditor::TextureSynthesisToolTests::FCharacterEditTextureSynthesisToolFakeModel>(GetInputsStruct(), GetOutputs(), RequiresHeadMesh(),
		HasStylizedExtension());
}

bool UCharacterEditTextureSynthesisToolTestConfig::ImportFakeModel(const FString& InVersion, FString& OutError)
{
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation") / TEXT("TextureSynthesisFakeModel") / InVersion);
	if (!FFileHelper::SaveStringToFile(InVersion, *(Directory / ModelFile)))
	{
		OutError = FString::Printf(TEXT("cannot write %s"), *(Directory / ModelFile));
		return false;
	}
	return ImportModel(Directory, OutError);
}

bool UCharacterEditTextureSynthesisToolTestConfig::ValidateModel(const UE::TextureSynthesis::IResourceSource& Source, FString& OutModelVersion, FInstancedStruct& OutModelInfo,
	FString& OutError) const
{
	FString Text;
	if (!UE::TextureSynthesis::ReadResourceText(Source, ModelFile, Text, OutError))
	{
		return false;
	}
	OutModelVersion = Text.TrimStartAndEnd();
	return true;
}

void UCharacterEditTextureSynthesisToolTestConfig::SetModelInfo(FConstStructView InModelInfo)
{
}

const UScriptStruct* UCharacterEditTextureSynthesisToolSecondTestConfig::GetInputsStruct() const
{
	return FCharacterEditTextureSynthesisToolSecondTestInputs::StaticStruct();
}

const UEnum* UCharacterEditTextureSynthesisToolSecondTestConfig::GetOutputsEnum() const
{
	return StaticEnum<ECharacterEditTextureSynthesisToolSecondTestOutput>();
}

const UScriptStruct* UCharacterEditTextureSynthesisToolStylizedTestConfig::GetInputsStruct() const
{
	return FStylizedTextureSynthesisInputs::StaticStruct();
}

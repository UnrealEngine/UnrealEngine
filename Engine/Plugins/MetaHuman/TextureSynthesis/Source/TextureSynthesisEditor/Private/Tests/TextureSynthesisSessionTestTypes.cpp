// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextureSynthesisSessionTestTypes.h"

#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ResourceSource.h"
#include "TextureSynthesisModel.h"
#include "TextureSynthesisModelKindsTestTypes.h"
#include "TextureSynthesisTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TextureSynthesisSessionTestTypes)

/** The kind tag of FTextureSynthesisSessionTestRequest. Not const, so that the linker cannot fold it with another kind's tag. */
static uint8 GTextureSynthesisSessionTestRequestKind = 0;

/** A request of the session test model: done at once, or once the test completes it. Waiting for it completes it. */
class FTextureSynthesisSessionTestRequest final : public UE::TextureSynthesis::FTextureRequestTask
{
public:
	FTextureSynthesisSessionTestRequest()
		: FTextureRequestTask(&GTextureSynthesisSessionTestRequestKind)
	{
	}

	virtual bool IsDone() const override
	{
		return !bHeld;
	}

	virtual void Wait() const override
	{
		bHeld = false;
	}

	virtual double GetStartGameThreadSeconds() const override
	{
		return 0.0;
	}

	const void* Owner = nullptr;
	int32 Value = 0;
	TArray<FName> Outputs;
	bool bFinished = false;
	mutable bool bHeld = false;
};

int32 FTextureSynthesisSessionTestControl::CompleteRequests()
{
	int32 NumCompleted = 0;
	for (const TWeakPtr<FTextureSynthesisSessionTestRequest>& Weak : HeldRequests)
	{
		if (const TSharedPtr<FTextureSynthesisSessionTestRequest> Request = Weak.Pin(); Request.IsValid() && Request->bHeld)
		{
			Request->bHeld = false;
			++NumCompleted;
		}
	}
	HeldRequests.Reset();
	return NumCompleted;
}

namespace UE::TextureSynthesis::Tests::Session
{
	class FSessionTestModel final : public ITextureSynthesisModel
	{
	public:
		FSessionTestModel(TSharedRef<FTextureSynthesisSessionTestControl> InControl, TArray<FName> InOutputs)
			: Control(InControl)
			, Outputs(MoveTemp(InOutputs))
			, bHoldLoad(InControl->bHoldLoads)
		{
			++Control->NumModels;
		}

		virtual bool Load(TSharedPtr<const IResourceSource> Source, FConstStructView Options, FString& OutError) override
		{
			Version.Reset();
			++Control->NumLoads;
			ON_SCOPE_EXIT
			{
				++Control->NumLoadsEnded;
			};
			if (bHoldLoad)
			{
				Control->LoadsReleased.Wait();
			}
			if (Control->bFailLoads)
			{
				OutError = FTextureSynthesisSessionTestControl::LoadError;
				return false;
			}
			return Source.IsValid() && ReadContentVersion(Source.ToSharedRef(), Version, OutError);
		}

		virtual bool SetHeadMesh(const FHeadMeshView& Mesh, FString& OutError) override
		{
			Control->Events.Add(FString::Printf(TEXT("set %g"), Mesh.Positions.IsEmpty() ? 0.0f : Mesh.Positions[0].X));
			return true;
		}

		virtual bool UpdateHeadMesh(const FHeadMeshView& Mesh, FString& OutError) override
		{
			Control->Events.Add(FString::Printf(TEXT("update %g"), Mesh.Positions.IsEmpty() ? 0.0f : Mesh.Positions[0].X));
			return true;
		}

		virtual TSharedPtr<FTextureRequestTask> StartTextureSynthesisRequestAsync(FConstStructView Inputs, TConstArrayView<FName> InOutputs, FString& OutError) override
		{
			const FTextureSynthesisSessionTestInputs* TestInputs = Inputs.GetPtr<const FTextureSynthesisSessionTestInputs>();
			if (!IsValid() || !TestInputs)
			{
				OutError = TEXT("The session test model is not loaded or got other inputs.");
				return nullptr;
			}
			const TSharedRef<FTextureSynthesisSessionTestRequest> Request = MakeShared<FTextureSynthesisSessionTestRequest>();
			Request->Owner = this;
			Request->Value = TestInputs->Value;
			Request->Outputs = TArray<FName>(InOutputs);
			Request->bHeld = Control->bHoldRequests;
			if (Request->bHeld)
			{
				Control->HeldRequests.Add(Request);
			}
			Control->Events.Add(FString::Printf(TEXT("start %d"), Request->Value));
			return Request;
		}

		virtual bool FinishRequest(FTextureRequestTask& Task, TMap<FName, FImage>& OutImages, FString& OutError) override
		{
			if (!Task.IsOfKind(&GTextureSynthesisSessionTestRequestKind) || static_cast<FTextureSynthesisSessionTestRequest&>(Task).Owner != this
				|| static_cast<FTextureSynthesisSessionTestRequest&>(Task).bFinished)
			{
				OutError = TEXT("The request is not an unfinished request of this model.");
				return false;
			}
			FTextureSynthesisSessionTestRequest& Request = static_cast<FTextureSynthesisSessionTestRequest&>(Task);
			Request.bFinished = true;
			Control->Events.Add(FString::Printf(TEXT("finish %d"), Request.Value));
			for (const FName Output : Request.Outputs)
			{
				FImage& Image = OutImages.Add(Output, FImage(1, 1, ERawImageFormat::BGRA8, EGammaSpace::sRGB));
				Image.AsBGRA8()[0] = FColor(static_cast<uint8>(Request.Value), 0, 0, 255);
			}
			return true;
		}

		virtual FString GetModelVersion() const override
		{
			return Version;
		}

		virtual bool ReadContentVersion(const TSharedRef<const IResourceSource>& Source, FString& OutVersion, FString& OutError) const override
		{
			FString Text;
			if (!ReadResourceText(*Source, UTextureSynthesisSessionTestConfig::ModelFile, Text, OutError))
			{
				return false;
			}
			OutVersion = FString::Printf(TEXT("session-%s"), *Text.TrimStartAndEnd());
			return true;
		}

		virtual bool RequiresRendering() const override
		{
			return false;
		}

		virtual bool IsValid() const override
		{
			return !Version.IsEmpty();
		}

	private:
		TSharedRef<FTextureSynthesisSessionTestControl> Control;
		TArray<FName> Outputs;
		bool bHoldLoad = false;
		FString Version;
	};
}

const TCHAR* const UTextureSynthesisSessionTestConfig::ModelFile = TEXT("session_model.txt");

const UScriptStruct* UTextureSynthesisSessionTestConfig::GetInputsStruct() const
{
	return FTextureSynthesisSessionTestInputs::StaticStruct();
}

const UScriptStruct* UTextureSynthesisSessionTestConfig::GetOptionsStruct() const
{
	return FTextureSynthesisSessionTestOptions::StaticStruct();
}

const UEnum* UTextureSynthesisSessionTestConfig::GetOutputsEnum() const
{
	return StaticEnum<ETextureSynthesisModelKindsTestOutput>();
}

TArray<FTextureSynthesisOutputInfo> UTextureSynthesisSessionTestConfig::GetOutputs(FConstStructView Options) const
{
	TArray<FTextureSynthesisOutputInfo> Infos;
	for (const FName Name : GetOutputNames())
	{
		FTextureSynthesisOutputInfo& Info = Infos.AddDefaulted_GetRef();
		Info.Name = Name;
		Info.Size = FIntPoint(1, 1);
	}
	return Infos;
}

TSharedPtr<UE::TextureSynthesis::ITextureSynthesisModel> UTextureSynthesisSessionTestConfig::CreateModel() const
{
	return MakeShared<UE::TextureSynthesis::Tests::Session::FSessionTestModel>(Control.IsValid() ? Control.ToSharedRef() : MakeShared<FTextureSynthesisSessionTestControl>(),
		GetOutputNames());
}

FString UTextureSynthesisSessionTestConfig::WriteModelFolder(const FString& InName, const FString& InText)
{
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("TextureSynthesisSession") / InName / FGuid::NewGuid().ToString());
	return FFileHelper::SaveStringToFile(InText, *(Directory / ModelFile)) ? Directory : FString();
}

bool UTextureSynthesisSessionTestConfig::ValidateModel(const UE::TextureSynthesis::IResourceSource& Source, FString& OutModelVersion, FInstancedStruct& OutModelInfo,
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

void UTextureSynthesisSessionTestConfig::SetModelInfo(FConstStructView InModelInfo)
{
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LandscapeTextureBackedRenderTarget.h"
#include "CoreGlobals.h"
#include "Misc/CoreDelegates.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "ImageCoreUtils.h"
#include "LandscapeDataAccess.h"
#include "LandscapePatchUtil.h" // CopyTextureOnRenderThread
#include "LandscapePatchLogging.h" 
#include "LandscapeTexturePatchPS.h"
#include "RenderGraphBuilder.h"
#include "TextureCompiler.h"
#include "RenderingAvailable.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "UObject/ObjectSaveContext.h"
#include "RenderCaptureInterface.h"

#if WITH_EDITOR
#include "RenderCooker/TextureBuildData.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(LandscapeTextureBackedRenderTarget)

namespace LandscapeTextureBackedRenderTargetLocals
{
#if WITH_EDITOR
	FAutoConsoleVariable CVarDiffOnCopyToInternalTexture(
		TEXT("LandscapePatch.TextureBackedRenderTarget.PerformDiff"),
		false,
		TEXT("For debug purposes : performs a pixel-to-pixel diff when copying from RT to internal texture in order to validate whether the operation is lossless (some formats are not, but the user is warned about it)"));

	FAutoConsoleVariable CVarSuppressLegacyHeightFormatWarning(
		TEXT("LandscapePatch.TextureBackedRenderTarget.SuppressLegacyHeightFormatWarning"),
		0,
		TEXT("Hides warnings informing the user of potential indeterminism issues due to the usage of the legacy height format for backing textures.\n"
			" 0: Show warnings\n"
			" 1: Demote warnings to logs\n"
			" 2: Hide warnings"));

	// Targets whose data is in the internal texture, which a process that could not render did not copy to the render target.
	// A target whose render target was reset since holds its data in the render target, as it would in a process that renders.
	TSet<TObjectKey<ULandscapeTextureBackedRenderTargetBase>> TargetsPendingCopyBack;
	int32 PruneTargetsPendingCopyBackAtNum = 64;

	void SetPendingCopyBack(ULandscapeTextureBackedRenderTargetBase& Target, bool bPending)
	{
		const TObjectKey<ULandscapeTextureBackedRenderTargetBase> TargetKey(&Target);
		if (!bPending)
		{
			// Also after rendering is available: the retry of a target still being built then must not copy over a reset.
			TargetsPendingCopyBack.Remove(TargetKey);
			return;
		}
		// FApp::CanEverRender() turns true during a late bring-up before the copy can run, so track targets until the handler has.
		if (FCoreRenderDelegates::IsRenderingAvailable(ERenderingAvailablePhase::Dependents))
		{
			return;
		}
		TargetsPendingCopyBack.Add(TargetKey);
		// Nothing removes a destroyed target in a process that never renders, so the dead ones are dropped as the set grows.
		if (TargetsPendingCopyBack.Num() >= PruneTargetsPendingCopyBackAtNum)
		{
			for (auto It = TargetsPendingCopyBack.CreateIterator(); It; ++It)
			{
				if (!It->ResolveObjectPtr())
				{
					It.RemoveCurrent();
				}
			}
			PruneTargetsPendingCopyBackAtNum = FMath::Max(64, TargetsPendingCopyBack.Num() * 2);
		}
	}
#endif // WITH_EDITOR
}

#if WITH_EDITOR
void ULandscapeTextureBackedRenderTargetBase::PreSave(FObjectPreSaveContext SaveContext)
{
	Super::PreSave(SaveContext);

	CopyToInternalTexture();
}

// This gets called not just when loading, but also after duplication.
void ULandscapeTextureBackedRenderTargetBase::PostLoad()
{
	Super::PostLoad();
	
	if (!bIsTemporarilyNonTransactional)
	{
		SetFlags(RF_Transactional);
		if (IsValid(InternalTexture))
		{
			InternalTexture->SetFlags(RF_Transactional);
		}
	}

	if (IsValid(InternalTexture))
	{
		InternalTexture->ConditionalPostLoad();

		ReinitializeRenderTarget(/*bClear*/ false);

		CopyBackFromInternalTexture();
		LandscapeTextureBackedRenderTargetLocals::SetPendingCopyBack(*this, /*bPending*/ true);
	}

	if (IsValid(RenderTarget) && !bIsTemporarilyNonTransactional)
	{
		RenderTarget->SetFlags(RF_Transactional);
	}
}

namespace LandscapeTextureBackedRenderTargetLocals
{
	// Copies back the pending targets, keeping those still being built off the game thread. Returns whether any remain.
	bool CopyBackPendingTargets()
	{
		for (auto It = TargetsPendingCopyBack.CreateIterator(); It; ++It)
		{
			ULandscapeTextureBackedRenderTargetBase* Target = It->ResolveObjectPtr();
			if (Target && Target->HasAnyInternalFlags(EInternalObjectFlags::Async))
			{
				continue;
			}
			It.RemoveCurrent();
			if (!Target || Target->IsTemplate() || Target->HasAnyFlags(RF_BeginDestroyed))
			{
				continue;
			}
			// The render target resource created in the Resources phase queued a clearing deferred update, which would erase the
			// copy. Consumed without clearing after the copy, which runs first on the render thread; where the copy is refused,
			// the clear initializes the render target instead.
			if (IsValid(Target->InternalTexture) && IsValid(Target->RenderTarget) && Target->CopyBackFromInternalTexture())
			{
				Target->RenderTarget->UpdateResourceImmediate(/*bClearRenderTarget = */false);
			}
		}
		return !TargetsPendingCopyBack.IsEmpty();
	}

	// Retries the targets still being built when rendering became available, each frame, as the frame delegates are what a
	// host that brings rendering up late broadcasts. Unbound with the module, so the delegate never calls into its unloaded
	// code; skipped once exit is requested, as static destruction may already have
	// destroyed the delegate.
	struct FPendingCopyBackRetry
	{
		FDelegateHandle BeginFrameHandle;

		~FPendingCopyBackRetry()
		{
			if (BeginFrameHandle.IsValid() && !IsEngineExitRequested())
			{
				FCoreDelegates::OnBeginFrame.Remove(BeginFrameHandle);
			}
		}
	};
	FPendingCopyBackRetry PendingCopyBackRetry;
}

// Loaded while the process could not render, the render target was never filled from the internal texture, and a save
// would copy it over the internal texture. Copying back only reads the internal texture, which nothing could have
// rendered newer data than.
static UE::RenderCore::FOnRenderingAvailableRegistration GTextureBackedRenderTargetsRenderingAvailable(ERenderingAvailablePhase::Dependents, []()
{
	using namespace LandscapeTextureBackedRenderTargetLocals;

	if (CopyBackPendingTargets() && !PendingCopyBackRetry.BeginFrameHandle.IsValid())
	{
		PendingCopyBackRetry.BeginFrameHandle = FCoreDelegates::OnBeginFrame.AddLambda([]()
		{
			if (!CopyBackPendingTargets())
			{
				FCoreDelegates::OnBeginFrame.Remove(PendingCopyBackRetry.BeginFrameHandle);
				PendingCopyBackRetry.BeginFrameHandle.Reset();
			}
		});
	}
});

// PreDuplicate is called not just when objects are copied in editor, but also when they are serialized for undo/redo.
void ULandscapeTextureBackedRenderTargetBase::PreDuplicate(FObjectDuplicationParameters& DupParams)
{
	Super::PreDuplicate(DupParams);

	CopyToInternalTexture();
}

// Called when serializing to text for copy/paste
void ULandscapeTextureBackedRenderTargetBase::ExportCustomProperties(FOutputDevice& Out, uint32 Indent)
{
	Super::ExportCustomProperties(Out, Indent);

	CopyToInternalTexture();
}

// Called after pasting
void ULandscapeTextureBackedRenderTargetBase::PostEditImport()
{
	Super::PostEditImport();

	if (IsValid(InternalTexture))
	{
		ReinitializeRenderTarget(/*bClear*/ false);

		CopyBackFromInternalTexture();
		LandscapeTextureBackedRenderTargetLocals::SetPendingCopyBack(*this, /*bPending*/ true);
	}
}

void ULandscapeTextureBackedRenderTargetBase::PostEditUndo()
{
	Super::PostEditUndo();

	if (IsValid(InternalTexture))
	{
		ReinitializeRenderTarget(/*bClear*/ false);

		CopyBackFromInternalTexture();
		LandscapeTextureBackedRenderTargetLocals::SetPendingCopyBack(*this, /*bPending*/ true);
	}
}

// This function is to support a workaround for UE-225445, where we need to temporarily mark internal objects non - transactional
//  It does so in a way that avoids them being re-marked transactional in PostLoad.
//  See comment in ULandscapeTexturePatch::GetComponentInstanceData() for details
void ULandscapeTextureBackedRenderTargetBase::SetTemporarilyNonTransactional(bool bInIsTemporarilyNonTransactional)
{
	if (bInIsTemporarilyNonTransactional)
	{
		ClearFlags(RF_Transactional);
		if (IsValid(InternalTexture))
		{
			InternalTexture->ClearFlags(RF_Transactional);
		}
		if (IsValid(RenderTarget))
		{
			RenderTarget->ClearFlags(RF_Transactional);
		}
	}
	else
	{
		SetFlags(RF_Transactional);
		if (IsValid(InternalTexture))
		{
			InternalTexture->SetFlags(RF_Transactional);
		}
		if (IsValid(RenderTarget))
		{
			RenderTarget->SetFlags(RF_Transactional);
		}
	}
	bIsTemporarilyNonTransactional = bInIsTemporarilyNonTransactional;
}

#endif // WITH_EDITOR

// Deprecated
void ULandscapeTextureBackedRenderTargetBase::SetUseInternalTextureOnly(bool bUseInternalTextureOnlyIn, bool bCopyExisting)
{
}

void ULandscapeTextureBackedRenderTargetBase::SetResolution(int32 SizeXIn, int32 SizeYIn)
{
#if WITH_EDITOR
	if (SizeXIn == SizeX && SizeYIn == SizeY)
	{
		return;
	}

	Modify();

	SizeX = SizeXIn;
	SizeY = SizeYIn;

	if (IsValid(RenderTarget))
	{
		RenderTarget->Modify();
		RenderTarget->InitAutoFormat(SizeX, SizeY);
		RenderTarget->UpdateResourceImmediate();
	}

	if (IsValid(InternalTexture))
	{
		InternalTexture->Modify();
		const ETextureSourceFormat TextureFormat = GetInternalTextureFormat();
		check(TextureFormat != TSF_Invalid);
		InternalTexture->GetPartial<FTextureBuildData>().Source.Init(SizeX, SizeY, 1, 1, TextureFormat);
		InternalTexture->UpdateResource();
		
		OnInternalTextureReinitialized();
	}
	LandscapeTextureBackedRenderTargetLocals::SetPendingCopyBack(*this, /*bPending*/ false);
#endif // WITH_EDITOR
}

void ULandscapeTextureBackedRenderTargetBase::Initialize(const FLinearColor& InClearColor)
{
#if WITH_EDITOR
	using namespace LandscapeTextureBackedRenderTargetLocals;

	if (!IsValid(InternalTexture) || !InternalTexture->GetResource())
	{
		InternalTexture = CreateInternalTexture();
	}

	const ETextureSourceFormat TextureFormat = GetInternalTextureFormat();
	check(TextureFormat != TSF_Invalid);
	InternalTexture->GetPartial<FTextureBuildData>().Source.Init(SizeX, SizeY, 1, 1, TextureFormat);
	InternalTexture->UpdateResource();

	OnInternalTextureReinitialized();

	ReinitializeRenderTarget(/*bClear*/ true, InClearColor);
	SetPendingCopyBack(*this, /*bPending*/ false);
#endif // WITH_EDITOR
}

void ULandscapeWeightTextureBackedRenderTarget::SetUseAlphaChannel(bool bUseAlphaChannelIn)
{
#if WITH_EDITOR
	if (bUseAlphaChannel == bUseAlphaChannelIn)
	{
		return;
	}
	Modify();
	bUseAlphaChannel = bUseAlphaChannelIn;

	// TODO: We could try to copy the non-alpha channel data across, but that is messy with
	// an unclear amount of benefit. It would seem odd for a user to want to write one
	// way but then discard/add the alpha channel afterward. Still, could revisit later.

	if (IsValid(RenderTarget))
	{
		RenderTarget->Modify();
		RenderTarget->RenderTargetFormat = GetRenderTargetFormat();
		RenderTarget->InitAutoFormat(SizeX, SizeY);
		RenderTarget->UpdateResourceImmediate();
	}
	if (IsValid(InternalTexture))
	{
		InternalTexture->Modify();
		const ETextureSourceFormat TextureFormat = GetInternalTextureFormat();
		check(TextureFormat != TSF_Invalid); // The texture format is always known for weightmaps
		InternalTexture->GetPartial<FTextureBuildData>().Source.Init(SizeX, SizeY, 1, 1, TextureFormat);
		InternalTexture->UpdateResource();

		OnInternalTextureReinitialized();
	}
	LandscapeTextureBackedRenderTargetLocals::SetPendingCopyBack(*this, /*bPending*/ false);
#endif // WITH_EDITOR
}

ETextureRenderTargetFormat ULandscapeWeightTextureBackedRenderTarget::GetRenderTargetFormat()
{
	return bUseAlphaChannel ? ETextureRenderTargetFormat::RTF_RGBA8 : ETextureRenderTargetFormat::RTF_R8;
}

ETextureSourceFormat ULandscapeWeightTextureBackedRenderTarget::GetInternalTextureFormat()
{
	return bUseAlphaChannel ? ETextureSourceFormat::TSF_BGRA8 : ETextureSourceFormat::TSF_G8;
}

bool ULandscapeTextureBackedRenderTargetBase::CopyBackFromInternalTexture()
{
#if WITH_EDITOR
	using namespace LandscapeTextureBackedRenderTargetLocals;

	if (!IsCopyingBackAndForthAllowed())
	{
		return false;
	}

	if (!ensure(IsValid(InternalTexture)))
	{
		return false;
	}
	InternalTexture->UpdateResource();
	FTextureCompilingManager::Get().FinishCompilation({ InternalTexture });

	if (!InternalTexture->GetResource())
	{
		return false;
	}

	bool bCreatedNewRenderTarget = false;
	if (!ensure(IsValid(RenderTarget)))
	{
		Modify();
		RenderTarget = NewObject<UTextureRenderTarget2D>(this);
		if (GetFlags() & RF_Transactional)
		{
			check(!bIsTemporarilyNonTransactional);
			RenderTarget->SetFlags(RF_Transactional);
		}
		bCreatedNewRenderTarget = true;
	}

	if (!ensure(InternalTexture->GetResource()->GetSizeX() == RenderTarget->SizeX
		&& InternalTexture->GetResource()->GetSizeY() == RenderTarget->SizeY
		&& RenderTarget->RenderTargetFormat == GetRenderTargetFormat()))
	{
		if (!bCreatedNewRenderTarget)
		{
			RenderTarget->Modify();
		}
		RenderTarget->RenderTargetFormat = GetRenderTargetFormat();
		RenderTarget->InitAutoFormat(InternalTexture->GetResource()->GetSizeX(), InternalTexture->GetResource()->GetSizeY());
		RenderTarget->UpdateResourceImmediate(/*bClearRenderTarget = */false);
	}

	FTextureResource* Source = InternalTexture->GetResource();
	FTextureResource* Destination = RenderTarget->GetResource();
	if (!ensure(Source && Destination))
	{
		return false;
	}

	ENQUEUE_RENDER_COMMAND(LandscapeTextureHeightPatchRTToTexture)(
		[Source, Destination](FRHICommandListImmediate& RHICmdList)
		{
			UE::Landscape::PatchUtil::CopyTextureOnRenderThread(RHICmdList, *Source, *Destination);
		});
#endif // WITH_EDITOR

	return true;
}


void ULandscapeHeightTextureBackedRenderTarget::PostLoad()
{
#if WITH_EDITOR
	if (!IsTemplate())
	{
		// If not set, that's because we are loading old data that hasn't been converted yet
		if (!TextureRequiresConversionFromLandscapeNativeFormatOptional.IsSet())
		{
			//  If the render target's format was RTF_RGBA8, it was already read/saved as-is in the previous version 
			//  of CopyBackFromInternalTexture/CopyToInternalTexture, in which case we don't need a conversion step when reading this data
			//  If it's any other format, it needs (a one-time) conversion in CopyBackFromInternalTexture : 
			bool bDoesInnerTextureRequireConversionFromLandscapeNativeFormat = (RenderTargetFormat != RTF_RGBA8);
		
			TextureRequiresConversionFromLandscapeNativeFormatOptional = bDoesInnerTextureRequireConversionFromLandscapeNativeFormat;
			// Indicate this format might contain precision issues : we expect this to be reset by the user when he's about to re-render to the render target :
			bWasBuiltFromLandscapeNativeFormat = bDoesInnerTextureRequireConversionFromLandscapeNativeFormat;
		}
	}
#endif // WITH_EDITOR

	Super::PostLoad();
}

void ULandscapeHeightTextureBackedRenderTarget::SetFormat(ETextureRenderTargetFormat FormatToUse)
{
#if WITH_EDITOR
	if (RenderTargetFormat == FormatToUse)
	{
		return;
	}

	Modify();
	RenderTargetFormat = FormatToUse;

	// We could try to copy over existing data, but that is not worth it.

	if (IsValid(RenderTarget))
	{
		RenderTarget->Modify();
		RenderTarget->RenderTargetFormat = GetRenderTargetFormat();
		RenderTarget->InitAutoFormat(SizeX, SizeY);
		RenderTarget->UpdateResourceImmediate();
	}

	// Changing the render target format is a hard reset : no need to worry about height format conversion anymore :
	TextureRequiresConversionFromLandscapeNativeFormatOptional = false;
	bWasBuiltFromLandscapeNativeFormat = false;
	LandscapeTextureBackedRenderTargetLocals::SetPendingCopyBack(*this, /*bPending*/ false);
#endif // WITH_EDITOR
}

bool ULandscapeTextureBackedRenderTargetBase::CopyToInternalTexture()
{
#if WITH_EDITOR
	using namespace LandscapeTextureBackedRenderTargetLocals;

	if (!IsCopyingBackAndForthAllowed())
	{
		return false;
	}

	if (!ensure(IsValid(RenderTarget)))
	{
		return false;
	}

	if (!(ensure(IsValid(InternalTexture)) && InternalTexture->GetResource()))
	{
		Modify();
		InternalTexture = CreateInternalTexture();
	}
	else
	{
		// CopyToInternalTexture currently gets called in many non-dirty cases because we do not yet have a way to
		// detect a true change to the render target. So, we set bAlwaysMarkDirty here to false to avoid spuriously
		// marking the package dirty, since the internal texture may not be changing.
		InternalTexture->Modify(false);
	}

	// Warn the user in case an invalid render target format is used 
	ValidateRenderTargetFormat();

	const ETextureSourceFormat TextureFormat = GetInternalTextureFormat();
	check(TextureFormat != TSF_Invalid); // With a valid render target, we should always have a valid texture format, since, for UTexture2D <-> UTextureRenderTarget2D, all formats are convertible

	// This call does a flush for us, so the render target should be updated.
	FText ErrorMessage;
	if (RenderTarget->UpdateTexture(InternalTexture, CTF_Default, /*InAlphaOverride = */nullptr, /*InTextureChangingDelegate =*/ [](UTexture*) {}, &ErrorMessage))
	{
		check(InternalTexture->GetPartial<FTextureBuildData>().Source.GetFormat() == TextureFormat); // If the internal texture was not of the proper format before, it should definitely be now
		InternalTexture->UpdateResource();
	}
	else
	{
		UE_LOGF(LogLandscapePatch, Error, "%ls : couldn't copy render target to internal texture: %ls",
			*GetPrettyOwnerNameForDebug(), *ErrorMessage.ToString());
		return false;
	}

	// For validation purposes only, perform a diff between the generated image and the render target. Outputs a black pixel when the conversion is lossless and the value of the absolute difference otherwise. 
	//  A render capture tool (e.g. RenderDoc) is needed for this to work 
	if (CVarDiffOnCopyToInternalTexture->GetBool())
	{
		// Create a single, debug, persistent, RT for all of our diffs (this is only useful for the duration of the render capture underneath, so we don't need more than one and we don't need to bother releasing it
		static UTextureRenderTarget2D* DiffRT = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), TEXT("DebugDiffRenderTarget"), RF_Standalone);
		DiffRT->RenderTargetFormat = RenderTarget->RenderTargetFormat;
		DiffRT->InitAutoFormat(RenderTarget->SizeX, RenderTarget->SizeY);
		DiffRT->UpdateResourceImmediate(/*bClearRenderTarget = */false);

		// Wait for the texture to be fully built, to make sure the comparison is sound
		InternalTexture->BlockOnAnyAsyncBuild();
		InternalTexture->WaitForStreaming();

		// For now, the resulting render target will simply be analyzed via a render capture tool so simply capture the whole diff operation via a FScopedCapture :
		RenderCaptureInterface::FScopedCapture Capture(true, TEXT("DiffTextures"));
		FTextureResource* Resource0 = RenderTarget->GetResource();
		FTextureResource* Resource1 = InternalTexture->GetResource();
		FTextureResource* DiffRTResource = DiffRT->GetResource();

		ENQUEUE_RENDER_COMMAND(LandscapeTextureHeightPatchRTToTexture)(
			[Resource0, Resource1, DiffRTResource](FRHICommandListImmediate& RHICmdList)
			{
				using namespace UE::Landscape;

				FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("DiffTextures"));

				FRDGTextureRef Texture0 = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(Resource0->GetTexture2DRHI(), TEXT("Texture0")));
				FRDGTextureRef Texture1 = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(Resource1->GetTexture2DRHI(), TEXT("Texture1")));

				FDiffLandscapePatchPS::FParameters* ShaderParams = GraphBuilder.AllocParameters<FDiffLandscapePatchPS::FParameters>();
				ShaderParams->InTexture0 = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(Texture0, 0));
				ShaderParams->InTexture1 = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(Texture1, 0));
				TRefCountPtr<IPooledRenderTarget> DiffRenderTarget = CreateRenderTarget(DiffRTResource->GetTexture2DRHI(), TEXT("DiffRT"));
				FRDGTextureRef DiffTexture = GraphBuilder.RegisterExternalTexture(DiffRenderTarget);
				ShaderParams->RenderTargets[0] = FRenderTargetBinding(DiffTexture, ERenderTargetLoadAction::ENoAction, /*InMipIndex = */0);

				FDiffLandscapePatchPS::AddToRenderGraph(RDG_EVENT_NAME("DiffTextures"), GraphBuilder, ShaderParams);

				GraphBuilder.Execute();
			});
	}
#endif // WITH_EDITOR

	return true;
}

bool ULandscapeHeightTextureBackedRenderTarget::CopyToInternalTexture()
{
	bool bSuccess = Super::CopyToInternalTexture();
	if (bSuccess)
	{
		// Indicate this texture has been successfully converted from the legacy landscape native format and can now be serialized as-is, since we don't rely on the landscape native format anymore
		if (TextureRequiresConversionFromLandscapeNativeFormatOptional.Get(/*Default = */true))
		{
			Modify();
			TextureRequiresConversionFromLandscapeNativeFormatOptional = false;
		}
	}

	return bSuccess;
}

ETextureSourceFormat ULandscapeHeightTextureBackedRenderTarget::GetInternalTextureFormat()
{
	// Mimic what UTextureRenderTarget2D::CanConvertToTexture does (this will be validated when performing the UpdateTexture call anyway), to go from ETextureRenderTargetFormat to ETextureSourceFormat
	EPixelFormat PixelFormat = GetPixelFormatFromRenderTargetFormat(RenderTargetFormat);
	// All supported render target formats should have a valid pixel format
	check(PixelFormat != PF_Unknown);
	ERawImageFormat::Type RawFormat = FImageCoreUtils::GetRawImageFormatForPixelFormat(PixelFormat);
	check(RawFormat != ERawImageFormat::Invalid);
	ETextureSourceFormat TextureFormat = FImageCoreUtils::ConvertToTextureSourceFormat(RawFormat);
	// And all render target formats should be convertible to textures 
	check(TextureFormat != TSF_Invalid);
	return TextureFormat;
}

bool ULandscapeHeightTextureBackedRenderTarget::CopyBackFromInternalTexture()
{
#if WITH_EDITOR
	using namespace LandscapeTextureBackedRenderTargetLocals;

	// Easy case : the texture format is not using the legacy format, just straight copy the result from the texture to the render target
	if (!TextureRequiresConversionFromLandscapeNativeFormatOptional.Get(/*Default = */false))
	{
		return Super::CopyBackFromInternalTexture();
	}

	// Then perform the previous code path, that re-interprets the texture data from its inner (legacy) native landscape format :
	if (!IsCopyingBackAndForthAllowed())
	{
		return false;
	}

	if (!ensure(IsValid(InternalTexture)))
	{
		return false;
	}

	InternalTexture->UpdateResource();
	FTextureCompilingManager::Get().FinishCompilation({ InternalTexture });

	if (!InternalTexture->GetResource())
	{
		return false;
	}

	bool bCreatedNewRenderTarget = false;
	if (!ensure(IsValid(RenderTarget)))
	{
		Modify();
		RenderTarget = NewObject<UTextureRenderTarget2D>(this);
		if (GetFlags() & RF_Transactional)
		{
			check(!bIsTemporarilyNonTransactional);
			RenderTarget->SetFlags(RF_Transactional);
		}
		bCreatedNewRenderTarget = true;
	}

	if (!ensure(InternalTexture->GetResource()->GetSizeX() == RenderTarget->SizeX
		&& InternalTexture->GetResource()->GetSizeY() == RenderTarget->SizeY
		&& RenderTarget->RenderTargetFormat == GetRenderTargetFormat()))
	{
		if (!bCreatedNewRenderTarget)
		{
			RenderTarget->Modify();
		}
		RenderTarget->RenderTargetFormat = GetRenderTargetFormat();
		RenderTarget->InitAutoFormat(InternalTexture->GetResource()->GetSizeX(), InternalTexture->GetResource()->GetSizeY());
		RenderTarget->UpdateResourceImmediate(/*bClearRenderTarget = */false);
	}

	FTextureResource* Source = InternalTexture->GetResource();
	FTextureResource* Destination = RenderTarget->GetResource();
	if (!ensure(Source && Destination))
	{
		return false;
	}

	// If we're in a different format, we need to "un-bake" the height from the texture.
	if (RenderTarget->RenderTargetFormat != ETextureRenderTargetFormat::RTF_RGBA8)
	{
		// Legacy format case : start by warning the user to request an update of the render target and a re-save
		FString WarningMessage = FString::Printf(TEXT("%ls : legacy data format found in internal texture for height texture-backed render target : this can lead to indeterminism issues because the legacy format "
			"was lossy in terms of precision. Please trigger a new render of the render target and re-save (CVar LandscapePatch.TextureBackedRenderTarget.SuppressLegacyHeightFormatWarning can also be used to suppress "
			"this warning, however the inderminism issue might remain until the render target is re-rendered)."),
			*GetPrettyOwnerNameForDebug());
		if (CVarSuppressLegacyHeightFormatWarning->GetInt() == 0)
		{
			UE_LOGF(LogLandscapePatch, Warning, "%ls", *WarningMessage);
		}
		else if (CVarSuppressLegacyHeightFormatWarning->GetInt() == 1)
		{
			UE_LOGF(LogLandscapePatch, Log, "%ls", *WarningMessage);
		}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
		ENQUEUE_RENDER_COMMAND(LandscapeTextureHeightPatchRTToTexture)(
			[ConversionParamsCopy = ConversionParams_DEPRECATED, Source, Destination](FRHICommandListImmediate& RHICmdList)
			{
				using namespace UE::Landscape;

				FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("LandscapeTextureHeightPatchConvertFromNative"));

				FRDGTextureRef SourceTexture = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(Source->GetTexture2DRHI(), TEXT("ConversionSource")));
				FRDGTextureRef DestinationTexture = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(Destination->GetTexture2DRHI(), TEXT("ConversionDestination")));

				FConvertBackFromNativeLandscapePatchPS::AddToRenderGraph(GraphBuilder, SourceTexture, DestinationTexture, ConversionParamsCopy);

				GraphBuilder.Execute();
			});
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
	else
	{
		// When formats match, we can just copy back and forth.
		ENQUEUE_RENDER_COMMAND(LandscapeTextureHeightPatchRTToTexture)(
			[Source, Destination](FRHICommandListImmediate& RHICmdList)
			{
				UE::Landscape::PatchUtil::CopyTextureOnRenderThread(RHICmdList, *Source, *Destination);
			});
	}
#endif // WITH_EDITOR

	return true;
}

void ULandscapeHeightTextureBackedRenderTarget::SetWasBuiltFromLandscapeNativeFormat(bool bInWasBuiltFromLandscapeNativeFormat)
{
	if (bInWasBuiltFromLandscapeNativeFormat != bWasBuiltFromLandscapeNativeFormat)
	{
		Modify();
		bWasBuiltFromLandscapeNativeFormat = bInWasBuiltFromLandscapeNativeFormat;
	}
}

bool ULandscapeTextureBackedRenderTargetBase::IsCopyingBackAndForthAllowed()
{
	UWorld* World = GetWorld();
	return IsValidChecked(this) && !IsTemplate()
		// Note that having a null world is ok because we get that temporarily while rerunning construction
		// scripts. However if we do have a world, it should be the normal editor one.
		&& (!World || (IsValid(World) && World->WorldType == EWorldType::Editor))
		&& FApp::CanEverRender();
}

FString ULandscapeTextureBackedRenderTargetBase::GetPrettyOwnerNameForDebug() const
{
	FString ActorName;
	if (const AActor* Actor = GetTypedOuter<AActor>())
	{
		ActorName = Actor->GetActorNameOrLabel();
	}

	FString OuterName;
	if (const UObject* Outermost = GetOuter())
	{
		OuterName = Outermost->GetFullName();
	}

	if (!ActorName.IsEmpty())
	{
		return FString::Printf(TEXT("%ls (actor : %ls)"), *OuterName, *ActorName);
	}

	return OuterName;
}

void ULandscapeTextureBackedRenderTargetBase::ReinitializeRenderTarget(bool bClear, const FLinearColor& InClearColor)
{
	if (!IsValid(RenderTarget))
	{
		Modify();
		RenderTarget = NewObject<UTextureRenderTarget2D>(this);
		if (GetFlags() & RF_Transactional)
		{
			check(!bIsTemporarilyNonTransactional);
			RenderTarget->SetFlags(RF_Transactional);
		}
	}
	else
	{
		RenderTarget->Modify();
	}
	RenderTarget->RenderTargetFormat = GetRenderTargetFormat();
	RenderTarget->InitAutoFormat(SizeX, SizeY);
	if (bClear)
	{
		RenderTarget->ClearColor = InClearColor;
	}
	RenderTarget->UpdateResourceImmediate(bClear);
}

#if WITH_EDITOR

bool ULandscapeTextureBackedRenderTargetBase::ValidateRenderTargetFormat()
{
	using namespace LandscapeTextureBackedRenderTargetLocals;
	if (!IsValid(RenderTarget))
	{
		return true;
	}

	// Warn against invalid RT formats
	if (RenderTarget->RenderTargetFormat == RTF_RGBA8_SRGB)
	{
		UE_LOGF(LogLandscapePatch, Warning, "%ls : the chosen Render Target format (RTF_RGBA8_SRGB) is not recommended (introduces gamma correction at render-time), prefer RTF_RGBA8",
			*GetPrettyOwnerNameForDebug());
		return false;
	}
	else if (RenderTarget->RenderTargetFormat == RTF_RGB10A2)
	{
		UE_LOGF(LogLandscapePatch, Warning, "%ls : the chosen Render Target format (RTF_RGB10A2) is lossy when it comes to conversion to/from texture and will introduce non-determinism, prefer RTF_RGBA8 or 16-bits formats",
			*GetPrettyOwnerNameForDebug());
		return false;
	}

	return true;
}

UTexture2D* ULandscapeTextureBackedRenderTargetBase::CreateInternalTexture()
{
	UTexture2D* Texture = NewObject<UTexture2D>(this);
	if (GetFlags() & RF_Transactional)
	{
		check(!bIsTemporarilyNonTransactional);
		Texture->SetFlags(RF_Transactional);
	}
	Texture->SRGB = false;
	Texture->GetPartial<FTextureBuildData>().MipGenSettings = TMGS_NoMipmaps;
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Clamp;
	// Don't use block compression :
	Texture->GetPartial<FTextureBuildData>().CompressionNone = true;
	// If we don't do this, then each newly created empty texture created will request the DDC to re-compile it,
	// which is problematic if the texture is being recreated over and over in a construction script.
	Texture->GetPartial<FTextureBuildData>().Source.UseHashAsGuid();

	return Texture;
}

void ULandscapeHeightTextureBackedRenderTarget::OnInternalTextureReinitialized()
{
	Super::OnInternalTextureReinitialized();

	// The internal texture has been reinitialized, so there's nothing to read from it anymore when running CopyBackFromInternalTexture : 
	TextureRequiresConversionFromLandscapeNativeFormatOptional = false;
}
#endif // WITH_EDITOR

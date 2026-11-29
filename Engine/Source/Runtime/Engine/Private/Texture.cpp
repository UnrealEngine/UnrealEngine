// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/Texture.h"

#include "CoreGlobals.h"
#include "EngineLogs.h"
#include "Modules/ModuleManager.h"
#include "Materials/Material.h"
#include "MaterialShared.h"
#include "Math/ColorList.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FeedbackContext.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/UObjectIterator.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureMipDataProviderFactory.h"
#include "ContentStreaming.h"
#include "Streaming/TextureStreamingHelpers.h"
#include "EngineUtils.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Engine/Engine.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "AssetCompilingManager.h"
#include "Engine/TextureLODSettings.h"
#include "ObjectCacheContext.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Rendering/StreamableTextureResource.h"
#include "RenderingAvailable.h"
#include "RenderingThread.h"
#include "RenderUtils.h"
#include "Interfaces/ITextureFormat.h"
#include "Interfaces/ITextureFormatModule.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "Compression/OodleDataCompression.h"
#include "Engine/TextureCube.h"
#include "Engine/RendererSettings.h"
#include "ColorManagement/ColorSpace.h"
#include "ImageCoreBP.h"
#include "ImageCoreUtils.h"
#include "ImageCoreDelta.h"
#include "ImageUtils.h"
#include "Algo/Unique.h"
#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "Async/ParallelFor.h"
#include "VirtualTextureEnum.h"

#if WITH_EDITOR
#include "Cooker/CookDeterminismHelper.h"
#include "DerivedDataBuildVersion.h"
#include "Math/GuardedInt.h"
#include "Misc/ScopeRWLock.h"
#include "Serialization/CompactBinaryWriter.h"
#include "TextureCompiler.h"
#include "TextureBuildUtilities.h"
#include "TextureDerivedDataBuildUtils.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(Texture)

#if WITH_EDITORONLY_DATA
	#include "EditorFramework/AssetImportData.h"
	#include "RenderCooker/TextureBuildData.h"
	#include "TextureImportData.h"
#endif

static TAutoConsoleVariable<int32> CVarVirtualTextures(
	TEXT("r.VirtualTextures"),
	1,
	TEXT("Enable virtual texture support"),
	ECVF_RenderThreadSafe | ECVF_ReadOnly);

static TAutoConsoleVariable<int32> CVarMobileVirtualTextures(
	FCVarDeprecationArgs{ TEXT("5.8"), EShadowCVarBehavior::Ensure, TEXT("r.Mobile.VirtualTextures is deprecated, use r.VirtualTextures in platform specific engine .ini files instead")},
	TEXT("r.Mobile.VirtualTextures"),
	0,
	TEXT("[DEPRECATED] Enable virtual texture suppport on mobile platforms."),
	ECVF_RenderThreadSafe | ECVF_ReadOnly
);

static TAutoConsoleVariable<int32> CVarVirtualTexturesAutoImport(
	TEXT("r.VT.EnableAutoImport"),
	0,
	TEXT("Import new textures as streaming virtual textures"),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarVirtualTexturesMenuRestricted(
	TEXT("r.VT.MenuRestricted"),
	0,
	TEXT("Restrict virtual texture menu options"),
	ECVF_Default);

// GSkipInvalidDXTDimensions prevents crash with non-4x4 aligned DXT
// if the Texture code is working correctly, this should not be necessary
// turn this bool off when possible ; FORT-515901
int32 GSkipInvalidDXTDimensions = 1;
static FAutoConsoleVariableRef CVarSkipInvalidDXTDimensions(
	TEXT("r.SkipInvalidDXTDimensions"),
	GSkipInvalidDXTDimensions,
	TEXT("If set will skip over creating DXT textures that are smaller than 4x4 or other invalid dimensions.")
);

DEFINE_LOG_CATEGORY(LogTexture);
DEFINE_LOG_CATEGORY(LogTextureUpload);

#if STATS
DECLARE_STATS_GROUP(TEXT("Texture Group"), STATGROUP_TextureGroup, STATCAT_Advanced);

// Declare the stats for each Texture Group.
#define DECLARETEXTUREGROUPSTAT(Group) DECLARE_MEMORY_STAT(TEXT(#Group),STAT_##Group,STATGROUP_TextureGroup);
FOREACH_ENUM_TEXTUREGROUP(DECLARETEXTUREGROUPSTAT)
#undef DECLARETEXTUREGROUPSTAT


// Initialize TextureGroupStatFNames array with the FNames for each stats.
FName GTextureGroupStatFNames[TEXTUREGROUP_MAX] =
	{
		#define ASSIGNTEXTUREGROUPSTATNAME(Group) GET_STATFNAME(STAT_##Group),
		FOREACH_ENUM_TEXTUREGROUP(ASSIGNTEXTUREGROUPSTATNAME)
		#undef ASSIGNTEXTUREGROUPSTATNAME
	};
#endif

// This is used to prevent the PostEditChange to automatically update the material dependencies & material context, in some case we want to manually control this
// to be more efficient.
ENGINE_API bool GDisableAutomaticTextureMaterialUpdateDependencies = false;

UTexture::FOnTextureSaved UTexture::PreSaveEvent;

static FName CachedGetLatestOodleSdkVersion();

UTexture::UTexture(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, PrivateResource(nullptr)
	, PrivateResourceRenderThread(nullptr)
	, TextureReference(*new FTextureReference())
{
	Availability = ETextureAvailability::GPU;
	SRGB = true;
	Filter = TF_Default;
	MipLoadOptions = ETextureMipLoadOptions::Default;
	VirtualTextureStreamingPriority = EVTProducerPriority::Normal;
#if WITH_EDITORONLY_DATA
	VirtualTextureStreaming = 0;
	CompressionYCoCg = 0;
	Downscale = 0.f;
	DownscaleOptions = ETextureDownscaleOptions::Default;
	CookPlatformTilingSettings = TextureCookPlatformTilingSettings::TCPTS_FromTextureGroup;
#endif // #if WITH_EDITORONLY_DATA

	if (FApp::CanEverRender() && !IsTemplate())
	{
		TextureReference.BeginInit_GameThread();
	}
}

#if WITH_EDITOR
void UTexture::SetModernSettingsForNewOrChangedTexture()
{
	UpdateOodleTextureSdkVersionToLatest();

	// here we can change values that must have different defaults for backwards compatibility
	// we set them to the new desired value here, the Texture constructor sets the legacy value
	
	if ( GetPartial<FTextureBuildData>().GetCompositeTexture() == nullptr )
	{
		GetPartial<FTextureBuildData>().CompositeTextureMode = CTM_Disabled;
	}

	// set AlphaCoverageThresholds to a better default than zero :
	if ( GetPartial<FTextureBuildData>().bDoScaleMipsForAlphaCoverage == false && GetPartial<FTextureBuildData>().AlphaCoverageThresholds == FVector4(0,0,0,0) )
	{
		GetPartial<FTextureBuildData>().AlphaCoverageThresholds = FVector4(0, 0, 0, 0.75f);
	}

	// bNormalizeNormals is ignored if we're not a normal map
	GetPartial<FTextureBuildData>().bNormalizeNormals = true;
	
	GetPartial<FTextureBuildData>().bUseNewMipFilter = true;
}
#endif

const FTextureResource* UTexture::GetResource() const
{
	if (IsInAnyRenderingThread())
	{
		return PrivateResourceRenderThread;
	}

	return PrivateResource;
}

FTextureResource* UTexture::GetResource()
{
	if (IsInParallelGameThread() || IsInGameThread() || IsInSlateThread() || IsInAsyncLoadingThread())
	{
		return PrivateResource;
	}
	else if (IsInParallelRenderingThread() || IsInRHIThread())
	{
		return PrivateResourceRenderThread;
	}

	ensureMsgf(false, TEXT("Attempted to access a texture resource from an unknown thread."));
	return nullptr;
}

UTexture::UTexture(FVTableHelper& Helper)
	: Super(Helper)
	, TextureReference(*new FTextureReference())
{
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
UTexture::~UTexture()
{
	delete& TextureReference;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void UTexture::SetResource(FTextureResource* InResource)
{
	check (!IsInActualRenderingThread() && !IsInRHIThread());

	// Each PrivateResource value must be updated in it's own thread because any
	// rendering code trying to access the Resource from this UTexture will
	// crash if it suddenly sees nullptr or a new resource that has not had it's InitRHI called.

	PrivateResource = InResource;
	ENQUEUE_RENDER_COMMAND(SetResourceRenderThread)([this, InResource](FRHICommandListImmediate& RHICmdList)
	{
		PrivateResourceRenderThread = InResource;
	});
}

void UTexture::ReleaseResource()
{
	if (PrivateResource)
	{
		check(!IsInActualRenderingThread() && !IsInRHIThread());

		UnlinkStreaming();

		// When using PlatformData, the resource shouldn't be released before it is initialized to prevent threading issues
		// where the platform data could be updated at the same time InitRHI is reading it on the renderthread.
		if (GetRunningPlatformData() && *GetRunningPlatformData())
		{
			WaitForPendingInitOrStreaming();
		}

		CachedSRRState.Clear();

		// Free the resource.
		FTextureResource* ToDelete = PrivateResource;
		PrivateResource = nullptr;

		ENQUEUE_RENDER_COMMAND(DeleteResource)([this, ToDelete](FRHICommandListImmediate& RHICmdList)
		{
			PrivateResourceRenderThread = nullptr;
			ToDelete->ReleaseResource();
			delete ToDelete;
		});
	}
}

#if WITH_EDITOR
// Textures loaded while the process could not render initialized neither their texture reference nor a resource.
// Every reference goes first: creating one texture's resource can finish another's build, which creates its resource then.
static UE::RenderCore::FOnRenderingAvailableRegistration GTexturesRenderingAvailable(ERenderingAvailablePhase::Resources, []()
{
	TSet<const UTexture*> TexturesWithUnboundResources;
	UE::RenderCore::RedoForAllObjects<UTexture>([&TexturesWithUnboundResources](UTexture& Texture)
	{
		if (!Texture.TextureReference.IsInitialized_GameThread())
		{
			Texture.TextureReference.BeginInit_GameThread();
		}
		else if (!Texture.TextureReference.IsInitialized())
		{
			// Marked initialized before the RHI existed, so its queued initialization may never have run.
			// Queueing it again does nothing for one that did.
			BeginInitResource(&Texture.TextureReference);
		}
		else
		{
			return;
		}
		if (Texture.GetResource())
		{
			// Created before the reference was initialized, so it resolved the reference to nothing.
			TexturesWithUnboundResources.Add(&Texture);
		}
	});

	UE::RenderCore::RedoForAllObjects<UTexture>([&TexturesWithUnboundResources](UTexture& Texture)
	{
		if (!Texture.GetResource() || TexturesWithUnboundResources.Contains(&Texture))
		{
			Texture.UpdateResource();
		}
	});
});
#endif // WITH_EDITOR

void UTexture::UpdateResourceWithParams(EUpdateResourceFlags InFlags)
{
	// Release the existing texture resource.
	ReleaseResource();

	//Dedicated servers have no texture internals
	if( FApp::CanEverRender() && !IsTemplate() )
	{
		// Create a new texture resource.
		FTextureResource* NewResource = CreateResource();

		if (GSkipInvalidDXTDimensions != 0)
		{
			if (FStreamableTextureResource* StreamableResource = NewResource ? NewResource->GetStreamableTextureResource() : nullptr)
			{
				uint32 SizeX = StreamableResource->GetSizeX();
				uint32 SizeY = StreamableResource->GetSizeY();
				uint32 SizeZ = StreamableResource->GetSizeZ();

				bool bIsBCN = false;
				switch (StreamableResource->GetPixelFormat())
				{
				case PF_DXT1:
				case PF_DXT3:
				case PF_DXT5:
				case PF_BC4:
				case PF_BC5:
				case PF_BC6H:
				case PF_BC7:
				{
					bIsBCN = true;
					break;
				}
				default:
					break;
				}

				if (bIsBCN && (SizeX < 4 || (SizeX % 4) != 0 || SizeY < 4 || (SizeY % 4) != 0))
				{
					FTexturePlatformData** PtrPlatformData = GetRunningPlatformData();
					const FTexturePlatformData* PlatformData = PtrPlatformData ? *PtrPlatformData : nullptr;
			
					int32 MipsNum=0;
					int32 NumNonStreamingMips=0;
					int32 NumNonOptionalMips=0;
					int32 PDSizeX=0;
					int32 PDSizeY=0;
					if ( PlatformData )
					{
						MipsNum = PlatformData->Mips.Num();
						bool bIsStreamingPossible = IsPossibleToStream();
						NumNonStreamingMips = PlatformData->GetNumNonStreamingMips(bIsStreamingPossible);
						NumNonOptionalMips = PlatformData->GetNumNonOptionalMips();
						PDSizeX = PlatformData->SizeX;
						PDSizeY = PlatformData->SizeY;
					}

					ensureMsgf( (SizeX%4)==0 && (SizeY%4) == 0, TEXT("Skipping init of %s texture %s with non 4x4-aligned size. Resource Size=%ix%ix%i. "
						"Texture PD Size=%dx%d, mips=%d, nonstreaming=%d, nonopt=%d, LODBias=%d,cinematic=%d."), 
						GPixelFormats[StreamableResource->GetPixelFormat()].Name, *GetName(), SizeX, SizeY, SizeZ,
						PDSizeX,PDSizeY,MipsNum,NumNonStreamingMips,NumNonOptionalMips,
						LODBias,NumCinematicMipLevels);

					delete NewResource;
					return;
				}
			}
		}

		check(!IsInActualRenderingThread() && !IsInRHIThread());

		if (NewResource)
		{
			LLM_SCOPE(ELLMTag::Textures);
			if (FStreamableTextureResource* StreamableResource = NewResource->GetStreamableTextureResource())
			{
				// State the gamethread coherent resource state.
				CachedSRRState = StreamableResource->GetPostInitState();
				if (CachedSRRState.IsValid())
				{
					// Cache the pending InitRHI flag.
					CachedSRRState.bHasPendingInitHint = true;
				}
			}

			if (FVirtualTexture2DResource* VirtualTextureResource = NewResource->GetVirtualTexture2DResource())
			{
				const uint8 NonStreamingMips = FMath::FloorLog2(VirtualTextureResource->GetTileSize());
				const uint8 NumMips = FMath::Min(VirtualTextureResource->GetNumMips(), FStreamableRenderResourceState::MAX_LOD_COUNT);
				const uint8 MaxStreamingMip = FMath::Min(VirtualTexturePrefetchMips, NumMips);
				
				if (MaxStreamingMip > NonStreamingMips)
				{
					CachedSRRState.Data = 0;
					CachedSRRState.bSupportsStreaming = 1;
					CachedSRRState.bSupportsVirtualStreaming = 1;
					CachedSRRState.NumNonStreamingLODs = NonStreamingMips;
					CachedSRRState.NumResidentLODs = NonStreamingMips;
					CachedSRRState.NumRequestedLODs = NonStreamingMips;
					CachedSRRState.NumNonOptionalLODs = MaxStreamingMip;
					CachedSRRState.MaxNumLODs = MaxStreamingMip;
					CachedSRRState.bHasPendingInitHint = true;
				}
			}

			PrivateResource = NewResource;

#if RHI_ENABLE_RESOURCE_INFO
			NewResource->SetOwnerName(FName(GetPathName()));
#endif

			// Init the texture reference, which needs to be set from a render command, since TextureReference.TextureReferenceRHI is gamethread coherent.
			ENQUEUE_RENDER_COMMAND(SetTextureReference)([this, NewResource](FRHICommandListImmediate& RHICmdList)
			{
				PrivateResourceRenderThread = NewResource;
				NewResource->SetTextureReference(TextureReference.TextureReferenceRHI);
				if (!TextureReference.TextureReferenceRHI.IsValid())
				{
					NewResource->SetPendingTextureReference(&TextureReference);
				}
				NewResource->InitResource(RHICmdList);
			});

			// Now that the resource is ready for streaming, bind it to the streamer.
			LinkStreaming();
		}
		else
		{
			SetResource(NewResource);
		}
	}
}

void UTexture::ExportCustomProperties(FOutputDevice& Out, uint32 Indent)
{
#if WITH_EDITOR
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	// Texture source data export : first, make sure it is ready for export :
	FinishCachePlatformData();

	GetPartial<FTextureBuildData>().Source.ExportCustomProperties(Out, Indent);

	Out.Logf(TEXT("\r\n"));
#endif // WITH_EDITOR
}

void UTexture::ImportCustomProperties(const TCHAR* SourceText, FFeedbackContext* Warn)
{
#if WITH_EDITOR
	GetPartial<FTextureBuildData>().Source.ImportCustomProperties(SourceText, Warn);

	BeginCachePlatformData();

	GetPartial<FTextureBuildData>().bCustomPropertiesImported = true;
#endif // WITH_EDITOR
}

void UTexture::PostEditImport()
{
#if WITH_EDITOR
	GetPartial<FTextureBuildData>().bIsImporting = true;

	if (GetPartial<FTextureBuildData>().bCustomPropertiesImported)
	{
		FinishCachePlatformData();
	}
#endif // WITH_EDITOR
}

bool UTexture::IsPostLoadThreadSafe() const
{
	return false;
}

/*static*/ bool UTexture::IsVirtualTexturingEnabled( const ITargetPlatformSettings * TargetPlatform /*= nullptr*/ )
{
	return UseVirtualTexturing(TargetPlatform);
}

#if WITH_EDITOR

bool UTexture::IsDefaultTexture() const
{
	// "IsDefaultTexture" actually means that a temporary default stand-in is being used
	//	 because the texture is being async built
	return false;
}

void UTexture::BlockOnAnyAsyncBuild()
{
	if (!IsAsyncCacheComplete())
	{
		FinishCachePlatformData();
	}
	
	if (IsDefaultTexture())
	{
		FTextureCompilingManager::Get().FinishCompilation({this});
	}
}

// Block on this texture's async build, and on any other textures using it as a composite.
static void BlockOnAnyAsyncBuildIncludingCompositeTextures(UTexture* InTexture)
{
	// Make sure no compilation is still ongoing for this texture.
	InTexture->BlockOnAnyAsyncBuild();

#if WITH_EDITORONLY_DATA
	{
		// if other textures are using it as a Composite, also block on THEM
		//	 their build action may be reading from it on other threads, must block them before it is modified/serialized
		FObjectCacheContextScope ObjectCache;
		for (UTexture* AffectedTexture : ObjectCache.GetContext().GetTexturesAffectedByTexture(InTexture))
		{
			AffectedTexture->BlockOnAnyAsyncBuild();
		}
	}
#endif
}

bool UTexture::Modify(bool bAlwaysMarkDirty)
{
	if (!IsAsyncCacheComplete())
	{
		// try to throw away the data since we're going to invalidate it anyway
		FAssetCompilingManager::Get().MarkCompilationAsCanceled({ this });
	}

	// Before applying any modification to the texture make sure no compilation is still
	// ongoing (for this texture or any texture using it as a composite).
	BlockOnAnyAsyncBuildIncludingCompositeTextures(this);

	return Super::Modify(bAlwaysMarkDirty);
}

bool UTexture::CanEditChange(const FProperty* InProperty) const
{
	if (InProperty)
	{
		const FName PropertyName = InProperty->GetFName();
				
		// Only enable chromatic adapation method when the white points differ.
		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(FTextureSourceColorSettings, ChromaticAdaptationMethod))
		{
			if (GetPartial<FTextureBuildData>().SourceColorSettings.ColorSpace == ETextureColorSpace::TCS_None)
			{
				return false;
			}

			const URendererSettings* Settings = GetDefault<URendererSettings>();
			return !Settings->WhiteChromaticityCoordinate.Equals(GetPartial<FTextureBuildData>().SourceColorSettings.WhiteChromaticityCoordinate);
		}

		// Virtual Texturing is only supported for Texture2D 
		static const FName VirtualTextureStreamingName = GET_MEMBER_NAME_CHECKED(UTexture, VirtualTextureStreaming);
		if (PropertyName == VirtualTextureStreamingName)
		{
			return this->IsA<UTexture2D>();
		}
	}

	return true;
}

void UTexture::UpdateOodleTextureSdkVersionToLatest(bool bDoPrePostEditChangeIfChanging)
{
	FName LatestVersion = CachedGetLatestOodleSdkVersion();
	if ( GetPartial<FTextureBuildData>().OodleTextureSdkVersion == LatestVersion )
	{
		return;
	}

	if ( bDoPrePostEditChangeIfChanging )
	{
		PreEditChange(nullptr);
	}

	// OodleTextureSdkVersion = get latest sdk version
	//	this needs to get the actual version number so it will be IO'd frozen (not just "latest")
	GetPartial<FTextureBuildData>().OodleTextureSdkVersion = LatestVersion;
	
	if ( bDoPrePostEditChangeIfChanging )
	{
		PostEditChange();
	}
}

// we're in WITH_EDITOR but not sure that's right, maybe move out?
// Beware: while ValidateSettingsAfterImportOrEdit should have been called on all Textures,
//	 it is not called on load at runtime
//   and it is not always called from dynamically generated textures
//	so you must not rely on the rules it sets up being true!
void UTexture::ValidateSettingsAfterImportOrEdit(bool * pRequiresNotifyMaterials)
{
	bool bRequiresNotifyMaterialsDummy = false;
	bool & bRequiresNotifyMaterials = pRequiresNotifyMaterials ? *pRequiresNotifyMaterials : bRequiresNotifyMaterialsDummy;

	// calling ValidateSettingsAfterImportOrEdit if all settings are already valid should be a nop
	// if you call ValidateSettingsAfterImportOrEdit twice, the second should do nothing

	// this will be called by PostEditChange() with no arg
		
#if WITH_EDITORONLY_DATA

	// GetMaximumDimension is virtual, for the current texture type, on the current (host) RHI
	//	not really right to ever be using it, queries should be about the target platform
	// GetMaximumDimensionOfNonVT is just a constant 16384
	// beware GetMaximumDimension() can be over 16384 but we don't support that; it should always be clamepd
	const int32 RHIMaximumDimension = FMath::Min<int32>(GetMaximumDimension(),GetMaximumDimensionOfNonVT());
	check( RHIMaximumDimension > 0 );

	if (GetPartial<FTextureBuildData>().Source.IsValid()) // we can have an empty source if the last source in a texture2d array is removed via the editor.
	{
		if ( GetPartial<FTextureBuildData>().MipGenSettings == TMGS_LeaveExistingMips && GetPartial<FTextureBuildData>().PowerOfTwoMode != ETexturePowerOfTwoSetting::None )
		{
			// power of 2 padding or stretching is not allowed with LeaveExistingMips
			UE_LOGF(LogTexture, Display, "Texture padding or resizing cannot be used with LeaveExistingMips, disabled. (%ls)", *GetName());

			GetPartial<FTextureBuildData>().PowerOfTwoMode = ETexturePowerOfTwoSetting::None;
		}

		// PadToPow2 for CubeMaps will almost never do something useful, but go ahead and allow it
		// PowerOfTwo actions on LongLat CubeMaps act on the source *before* converting to a cube
		//	 which is pretty pointless (output cube will always be pow2 anyway)
		//	 but again, allow it if it's requested
		
		if ( GetPartial<FTextureBuildData>().PowerOfTwoMode == ETexturePowerOfTwoSetting::ResizeToSpecificResolution && !this->IsA<UTexture2D>() )
		{
			// currently resizing is only supported for 2D textures, but can be implemented for other types of textures in the future
			UE_LOGF(LogTexture, Display, "Currently resizing is only supported for Texture2D, forcing PowerOfTwoMode to None. (%ls)", *GetName());

			GetPartial<FTextureBuildData>().PowerOfTwoMode = ETexturePowerOfTwoSetting::None;
		}

		GetPartial<FTextureBuildData>().ResizeDuringBuildX = FMath::Max(0, FMath::Min(RHIMaximumDimension, GetPartial<FTextureBuildData>().ResizeDuringBuildX));
		GetPartial<FTextureBuildData>().ResizeDuringBuildY = FMath::Max(0, FMath::Min(RHIMaximumDimension, GetPartial<FTextureBuildData>().ResizeDuringBuildY));

		// IsPowerOfTwo only checks XY
		bool bIsPowerOfTwo = GetPartial<FTextureBuildData>().Source.AreAllBlocksPowerOfTwo();
		if ( ! FMath::IsPowerOfTwo(GetPartial<FTextureBuildData>().Source.GetVolumeSizeZ()) )
		{
			bIsPowerOfTwo = false;
		}
		if ( GetPartial<FTextureBuildData>().PowerOfTwoMode != ETexturePowerOfTwoSetting::None )
		{
			bIsPowerOfTwo = true;
		}
		if ( GetPartial<FTextureBuildData>().Source.IsLongLatCubemap() )
		{
			// longlat cube always generates pow2 output
			bIsPowerOfTwo = true;
		}
		// ?? bug ?? bIsPowerOfTwo does not consider ResizeDuringBuildX

		// note: NeverStream used to be turned on here if !bIsPowerOfTwo
		//	now we leave it off to reflect artist intent, and rely on it being set at runtime by IsPossibleToStream
		
		const int32 LargerSourceDimension = FMath::Max( GetPartial<FTextureBuildData>().Source.GetSizeX() , GetPartial<FTextureBuildData>().Source.GetSizeY() );
		bool bLargeTextureMustBeVT = LargerSourceDimension > GetMaximumDimensionOfNonVT();

		// note : checking the VirtualTextureStreaming without checking the TargetPlatform is potentially buggy
		//	if the VT-enabled-ness of the platforms is not all the same as the Editor host platform

		if ( VirtualTextureStreaming && ! IsVirtualTexturingEnabled() )
		{
			// VT was turned on for this texture, but off for the project
			//	fix it now, turn off on the texture:
			UE_LOGF(LogTexture, Display, "Texture %ls was VT, but VT is off on the project, turning off on texture.", *GetName());
			VirtualTextureStreaming = false;
			bRequiresNotifyMaterials = true;
		}

		if ( bLargeTextureMustBeVT && ! VirtualTextureStreaming && ( GetPartial<FTextureBuildData>().MaxTextureSize == 0 || GetPartial<FTextureBuildData>().MaxTextureSize > RHIMaximumDimension ) )
		{
			if ( IsVirtualTexturingEnabled() )
			{
				if ( GetTextureClass() == ETextureClass::TwoD )
				{
					UE_LOGF(LogTexture, Display, "Large Texture %ls Dimension=%d changed to VT; to disable VT set MaxTextureSize first", *GetName(), LargerSourceDimension);
					VirtualTextureStreaming = true;
					bRequiresNotifyMaterials = true;
				}
				else
				{
					UE_LOGF(LogTexture, Warning, "Large Texture %ls Dimension=%d needs to be VT but is not 2d, changing MaxTextureSize", *GetName(), LargerSourceDimension);
				
					GetPartial<FTextureBuildData>().MaxTextureSize = RHIMaximumDimension;
				}
			}
			else
			{
				UE_LOGF(LogTexture, Warning, "Large Texture %ls Dimension=%d must be VT but VirtualTextures are disabled, changing MaxTextureSize", *GetName(), LargerSourceDimension);

				GetPartial<FTextureBuildData>().MaxTextureSize = RHIMaximumDimension;
			}
		}
	
		if (VirtualTextureStreaming)
		{
			// note: does not check CVAR VT enabled! may not actually be VT

			if (!bIsPowerOfTwo)
			{
				if ( bLargeTextureMustBeVT || GetPartial<FTextureBuildData>().Source.GetNumBlocks() > 1 )
				{
					UE_LOGF(LogTexture, Warning, "Large VT \"%ls\", must be padded to power-of-2 for VT support (%" INT64_FMT "x%" INT64_FMT ")", *GetName(), GetPartial<FTextureBuildData>().Source.GetSizeX(),GetPartial<FTextureBuildData>().Source.GetSizeY());
					// VT nonpow2 will fail to build
					// force it into a state that will succeed? or just let it fail?
					// you can either pad to pow2 or set MaxTextureSize and turn off VT
					GetPartial<FTextureBuildData>().PowerOfTwoMode = ETexturePowerOfTwoSetting::PadToPowerOfTwo;
				}
				else
				{
					UE_LOGF(LogTexture, Warning, "VirtualTextureStreaming not supported for \"%ls\", texture size is not a power-of-2", *GetName());
					VirtualTextureStreaming = false;
					bRequiresNotifyMaterials = true;
				}
			}

			if (LODGroup == TEXTUREGROUP_ColorLookupTable)
			{
				UE_LOGF(LogTexture, Warning, "VirtualTextureStreaming is not compatible with ColorLookupTable LODGroup as virtual textures require mips (%ls)", *GetName());
				VirtualTextureStreaming = false;
				bRequiresNotifyMaterials = true;
			}

			// VTs require mips as VT memory management assumes 1:1 texel/pixel mapping, which requires mips to enforce.
			if (GetPartial<FTextureBuildData>().MipGenSettings == TMGS_NoMipmaps)
			{
				UE_LOGF(LogTexture, Display, "Virtual textures require mips and MipGenSettings is NoMipmaps: Forcing to SimpleAverage (%ls)", *GetName());
				GetPartial<FTextureBuildData>().MipGenSettings = TMGS_SimpleAverage;
			}
		}

		// Make sure settings are correct for LUT textures.
		if (LODGroup == TEXTUREGROUP_ColorLookupTable)
		{
			if ( GetPartial<FTextureBuildData>().MipGenSettings != TMGS_NoMipmaps || SRGB != false )
			{
				GetPartial<FTextureBuildData>().MipGenSettings = TMGS_NoMipmaps;
				SRGB = false;
				bRequiresNotifyMaterials = true;
			}
		}
	} // end if valid source
#endif // #if WITH_EDITORONLY_DATA

	// check TC_ CompressionSettings that should have SRGB off
	const bool bPreventSRGB = CompressionSettings == TC_Alpha || CompressionSettings == TC_Normalmap || CompressionSettings == TC_Masks || 
		UE::TextureDefines::IsHDR(CompressionSettings);
	if (bPreventSRGB && SRGB == true)
	{
		SRGB = false;
		bRequiresNotifyMaterials = true;
	}

#if WITH_EDITORONLY_DATA
	if ( ! SRGB )
	{
		// bUseLegacyGamma will be ignored if SRGB is off
		// go ahead and switch it off
		GetPartial<FTextureBuildData>().bUseLegacyGamma = false;
	}

	if (GetPartial<FTextureBuildData>().MaxTextureSize <= 0)
	{
		GetPartial<FTextureBuildData>().MaxTextureSize = 0;
	}
	else
	{
		GetPartial<FTextureBuildData>().MaxTextureSize = FMath::Min<int32>(FMath::RoundUpToPowerOfTwo(GetPartial<FTextureBuildData>().MaxTextureSize), RHIMaximumDimension);
	}
#endif
	
	NumCinematicMipLevels = FMath::Max<int32>( NumCinematicMipLevels, 0 );
}

void UTexture::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UTexture_PostEditChangeProperty);

	Super::PostEditChangeProperty(PropertyChangedEvent);

	ON_SCOPE_EXIT
	{
		// PostEditChange is the last step in the import sequence (PreEditChange/PostEditImport/PostEditChange, called twice : see further details) so reset the import-related flags here:
		GetPartial<FTextureBuildData>().bIsImporting = false;
		GetPartial<FTextureBuildData>().bCustomPropertiesImported = false;
	};

	// When PostEditChange is called as part of the import process (PostEditImport has just been called), it may be called twice : once for the (sub-)object declaration, and once for the definition, the latter being 
	//  when ImportCustomProperties is called. Because texture bulk data is only being copied to in ImportCustomProperties, it's invalid to do anything the first time so we postpone it to the second call :
	if (GetPartial<FTextureBuildData>().bIsImporting && !GetPartial<FTextureBuildData>().bCustomPropertiesImported)
	{
		return;
	}

	// assume there was a change that needs a new lighting guid :
	SetLightingGuid();

	// Determine whether any property that requires recompression of the texture, or notification to Materials has changed.
	bool RequiresNotifyMaterials = false;
	bool DeferCompressionWasEnabled = false;
	bool bInvalidatesMaterialShaders = true;	// too conservative, but as to not change the current behavior

	FProperty* PropertyThatChanged = PropertyChangedEvent.Property;
	
	ValidateSettingsAfterImportOrEdit(&RequiresNotifyMaterials);

	if ( PropertyThatChanged == nullptr && RequiresNotifyMaterials )
	{
		// if RequiresNotifyMaterials was turned on by Validate
		// for a PostEditChange() with no Property
		// no need to Notify
		// @@ ?? what ? that doesn't seem right, if Validate changed VirtualStreaming you do need to notify
		RequiresNotifyMaterials = false;
	}

	if( PropertyThatChanged )
	{
		static const FName CompressionSettingsName = GET_MEMBER_NAME_CHECKED(UTexture, CompressionSettings);
		static const FName LODGroupName = GET_MEMBER_NAME_CHECKED(UTexture, LODGroup);
		static const FName DeferCompressionName = GET_MEMBER_NAME_CHECKED(FTextureBuildData, DeferCompression);
		static const FName SrgbName = GET_MEMBER_NAME_CHECKED(UTexture, SRGB);
		static const FName VirtualTextureStreamingName = GET_MEMBER_NAME_CHECKED(UTexture, VirtualTextureStreaming);
		static const FName FilterName = GET_MEMBER_NAME_CHECKED(UTexture, Filter);
#if WITH_EDITORONLY_DATA
		static const FName SourceColorSpaceName = GET_MEMBER_NAME_CHECKED(FTextureSourceColorSettings, ColorSpace);
		static const FName CompressionQualityName = GET_MEMBER_NAME_CHECKED(FTextureBuildData, CompressionQuality);
		static const FName OodleTextureSdkVersionName = GET_MEMBER_NAME_CHECKED(FTextureBuildData, OodleTextureSdkVersion);
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		static const FName CompositeTextureName = GET_MEMBER_NAME_CHECKED(FTextureBuildData, CompositeTexture);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif //WITH_EDITORONLY_DATA

		const FName PropertyName = PropertyThatChanged->GetFName();

		if ((PropertyName == CompressionSettingsName) ||
			(PropertyName == FilterName) ||
			(PropertyName == LODGroupName) ||
			(PropertyName == SrgbName))
		{
			RequiresNotifyMaterials = true;
			
			if (PropertyName == LODGroupName)
			{
				// should this be in Validate ? or only when switching to this LODGroup ? (allowing change after)
				if (LODGroup == TEXTUREGROUP_8BitData)
				{
					CompressionSettings = TC_VectorDisplacementmap;
					SRGB = false;
					Filter = TF_Default;
					GetPartial<FTextureBuildData>().MipGenSettings = TMGS_FromTextureGroup;
				}
				else if (LODGroup == TEXTUREGROUP_16BitData)
				{
					CompressionSettings = TC_HDR;
					SRGB = false;
					Filter = TF_Default;
					GetPartial<FTextureBuildData>().MipGenSettings = TMGS_FromTextureGroup;
				}
				else if ( (uint32)LODGroup >= (uint32)TEXTUREGROUP_MAX )
				{
					// "MAX" is actually the count and not a valid value
					// UE enum code is inconsistent about handling this, sometimes it treats TEXTUREGROUP_MAX as a settable value

					UE_LOGF(LogTexture, Warning, "LODGroup was invalid in uasset [%d vs num=%d], changled to 0.  Fix content and re-save : %ls", 
						(int)LODGroup,(int)TEXTUREGROUP_MAX,*GetPathName());
			
					LODGroup = (TextureGroup)0;
				}
			}
		}
		else if (PropertyName == DeferCompressionName)
		{
			DeferCompressionWasEnabled = GetPartial<FTextureBuildData>().DeferCompression;
		}
#if WITH_EDITORONLY_DATA
		else if (PropertyName == SourceColorSpaceName)
		{
			GetPartial<FTextureBuildData>().SourceColorSettings.UpdateColorSpaceChromaticities();
		}
		else if (PropertyName == CompressionQualityName)
		{
			RequiresNotifyMaterials = true;
			bInvalidatesMaterialShaders = false;
		}
		else if (PropertyName == VirtualTextureStreamingName)
		{
			RequiresNotifyMaterials = true;
		}
		else if (PropertyName == OodleTextureSdkVersionName)
		{
			// if you write "latest" in editor it becomes the number of the latest version
			static const FName NameLatest("latest");
			static const FName NameCurrent("current");
			if ( GetPartial<FTextureBuildData>().OodleTextureSdkVersion == NameLatest || GetPartial<FTextureBuildData>().OodleTextureSdkVersion == NameCurrent )
			{
				GetPartial<FTextureBuildData>().OodleTextureSdkVersion = CachedGetLatestOodleSdkVersion();
			}
		}
		else if ( PropertyName == CompositeTextureName )
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			if (GetPartial<FTextureBuildData>().CompositeTexture && GetPartial<FTextureBuildData>().CompositeTexture->GetPartial<FTextureBuildData>().CompositeTexture == this)
			{
				UE_LOGF(LogTexture, Warning, "Cycle detected: Requested composite texture has this texture as its composite texture!");
				GetPartial<FTextureBuildData>().CompositeTexture = nullptr;
			}
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
			GetPartial<FTextureBuildData>().NotifyIfCompositeTextureChanged();
		}
#endif //WITH_EDITORONLY_DATA
	}

	// PostEditChange() with no property is called at load time , which goes in here
	if (!PropertyThatChanged && !GDisableAutomaticTextureMaterialUpdateDependencies)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UpdateDependentMaterials);

		// Update any material that uses this texture and must force a recompile of cache resource
		FObjectCacheContextScope ObjectCache;

		TArray<UMaterial*> MaterialsToUpdate;
		TSet<UMaterial*> BaseMaterialsThatUseThisTexture;
		for (UMaterialInterface* MaterialInterface : ObjectCache.GetContext().GetMaterialsAffectedByTexture(this))
		{
			UMaterial* Material = MaterialInterface->GetMaterial();
			bool MaterialAlreadyCompute = false;
			BaseMaterialsThatUseThisTexture.Add(Material, &MaterialAlreadyCompute);
			if (!MaterialAlreadyCompute)
			{
				if (Material->NeedsRecompileForTextureEdit(this))
				{
					MaterialsToUpdate.Add(Material);
					Material->UpdateMaterialShaderCacheAndTextureReferences();
				}
			}
		}

		if (MaterialsToUpdate.Num())
		{
			FMaterialUpdateContext UpdateContext;

			for (UMaterial* MaterialToUpdate: MaterialsToUpdate)
			{
				UpdateContext.AddMaterial(MaterialToUpdate);
			}
		}
	}

	// If it's a render target, we always need to update the resource, to avoid an assert when rendering to it,
	// due to a mismatch between the render target and scene render.
	if ( (PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive) == 0 || GetTextureClass() == ETextureClass::RenderTarget )
	{
		// Update the texture resource. This will recache derived data if necessary
		// which may involve recompressing the texture.

		// Note for RenderTarget :
		// if PIE is running, this will cause the RenderTarget to refresh
		// if PIE is not running, this will change the RenderTarget to black
		// in some cases you must always do this even if PIE is not running (eg. if changing size or format)
		// but in other cases you could skip this UpdateResource to leave the existing rendertarget contents valid
		// -> not attempting to do that for now

		UpdateResource();
	}

	// Notify any loaded material instances if changed our compression format
	if (RequiresNotifyMaterials)
	{
		NotifyMaterials(bInvalidatesMaterialShaders ? ENotifyMaterialsEffectOnShaders::Default : ENotifyMaterialsEffectOnShaders::DoesNotInvalidate);
	}
		
#if WITH_EDITORONLY_DATA
	// any texture that is referencing this texture as CompositeTexture needs to be informed
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UpdateDependentTextures);

		FObjectCacheContextScope ObjectCache;
		for (UTexture* Texture : ObjectCache.GetContext().GetTexturesAffectedByTexture(this))
		{
			Texture->PostEditChange();
		}
	}
#endif

	for (UAssetUserData* Datum : AssetUserData)
	{
		if (Datum != nullptr)
		{
			Datum->PostEditChangeOwner(PropertyChangedEvent);
		}
	}
}

void UTexture::SetVirtualTextureStreaming(bool bVirtualTextureStreaming)
{
	if (VirtualTextureStreaming != bVirtualTextureStreaming)
	{
		VirtualTextureStreaming = bVirtualTextureStreaming;

		FPropertyChangedEvent PropertyChangedEvent(UTexture::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UTexture, VirtualTextureStreaming)));
		PostEditChangeProperty(PropertyChangedEvent);
	}
}

#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
static bool IsEnableLegacyAlphaCoverageThresholdScaling()
{
	static bool bConfigBool = GConfig->GetBoolOrDefault(TEXT("Texture"), TEXT("EnableLegacyAlphaCoverageThresholdScaling"), false, GEditorIni);
	return bConfigBool;
}
#endif

void UTexture::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);

#if WITH_EDITORONLY_DATA
	GetPartial<FTextureBuildData>().NotifyIfCompositeTextureChanged();
#endif

	Super::Serialize(Ar);
	
	FStripDataFlags StripFlags(Ar);

	/** Legacy serialization. */
#if WITH_EDITORONLY_DATA

	if (Ar.IsLoading())
	{
		GetPartial<FTextureBuildData>().LoadedMainStreamObjectVersion = Ar.CustomVer(FUE5MainStreamObjectVersion::GUID);
	}

	// When new mip filter is ready to be enabled:
	// * change "bUseNewMipFilter = false;" to true in UTexture constructor above
	// * change "bool bUseNewMipFilter = false;" member to true in "UTexture" class, in "Texture.h" file
	// * change "bool bUseNewMipFilter = false;" member to true in "UTextureFactory" class, in "TextureFactory.h" file
	// * change "bUseNewMipFilter(false) to true in "FTextureBuildSettings" constructor, in "TextureCompressorModule.h" file
	// * change "ExistingbUseNewMipFilter = false" to true in UTextureFactory::FactoryCreateBinary method, in "EditorFactories.cpp" file
	// * add "TextureUseNewMipFilter" value in "FUE5MainStreamObjectVersion" enum, in "UE5MainStreamObjectVersion.h" file
	// * uncomment if statement below

	//if (Ar.IsLoading() && Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) < FUE5MainStreamObjectVersion::TextureUseNewMipFilter)
	//{
	//	// Old textures should not use new mip filter for maintaining exacty the same output as before (to not increase patch size)
	//	bUseNewMipFilter = false;
	//}

	if (Ar.IsLoading() && Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) < FUE5MainStreamObjectVersion::TextureDoScaleMipsForAlphaCoverage)
	{
		// bDoScaleMipsForAlphaCoverage was not transmitted in old versions
		//	and AlphaCoverageThresholds was being incorrectly set to (0,0,0,1)
		check( GetPartial<FTextureBuildData>().bDoScaleMipsForAlphaCoverage == false );
	
		if ( GetPartial<FTextureBuildData>().AlphaCoverageThresholds != FVector4(0,0,0,0) && GetPartial<FTextureBuildData>().AlphaCoverageThresholds != FVector4(0,0,0,1) )
		{
			// AlphaCoverageThresholds is a non-default value, assume that means they wanted it on
			GetPartial<FTextureBuildData>().bDoScaleMipsForAlphaCoverage = true;
		}
		else if ( GetPartial<FTextureBuildData>().AlphaCoverageThresholds == FVector4(0,0,0,1) )
		{
			// if value is (0,0,0,1)
			//	that was previously incorrectly being set by default and enabling alpha coverage processing
			// we don't want that, but to optionally preserve old behavior you can set a config option
			GetPartial<FTextureBuildData>().bDoScaleMipsForAlphaCoverage = IsEnableLegacyAlphaCoverageThresholdScaling();
		}
	}

	if (!StripFlags.IsEditorDataStripped())
	{
#if WITH_EDITOR
		FScopeLock BulkDataExclusiveScope(&GetPartial<FTextureBuildData>().Source.BulkDataLock.Get());
#endif

		if (Ar.IsLoading() && Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) < FUE5MainStreamObjectVersion::VirtualizedBulkDataHaveUniqueGuids)
		{
			if (Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) < FUE5MainStreamObjectVersion::TextureSourceVirtualization)
			{
				FByteBulkData TempBulkData;
				TempBulkData.Serialize(Ar, this);

				FGuid LegacyPersistentId = GetPartial<FTextureBuildData>().Source.GetId();
				GetPartial<FTextureBuildData>().Source.BulkData.CreateFromBulkData(TempBulkData, LegacyPersistentId, this);
			}
			else
			{
				GetPartial<FTextureBuildData>().Source.BulkData.Serialize(Ar, this, false /* bAllowRegister */);
				GetPartial<FTextureBuildData>().Source.BulkData.CreateLegacyUniqueIdentifier(this);
			}

		}
		else
		{
			GetPartial<FTextureBuildData>().Source.BulkData.Serialize(Ar, this);
		}
	}

	if (Ar.IsLoading())
	{
		// EnsureBlocksAreSorted here should do nothing, because it only sets them if they were not saved
		//	if they were saved, they are not changed
		// this mainly acts to create a BlockDataOffsets array for legacy non-UDIM textures that had none
		GetPartial<FTextureBuildData>().Source.EnsureBlocksAreSorted();

		if (Ar.UEVer() < VER_UE4_TEXTURE_LEGACY_GAMMA)
		{
			GetPartial<FTextureBuildData>().bUseLegacyGamma = true;
		}
	}

	if (Ar.IsCooking() && VirtualTextureStreaming)
	{
		if (IsVirtualTexturingEnabled(Ar.CookingTarget()) == false)
		{
			UE_LOGF(LogTexture, Display, "%ls is marked for virtual streaming but virtual texture streaming is not available.", *GetPathName());
		}
	}
	
	if (Ar.IsLoading())
	{
		// bPNGCompressed is now deprecated and CompressionFormat should be used to detect PNG compression
		// update old assets that did not have CompressionFormat set
		// 
		// - In old versions, CompressionFormat did not exist (so it will load in as None), and bPNGCompressed is used
		//   as the source to set CompressionFormat
		// - In new versions, bPNGCompressed is deprecated, never written (so will load as false), and CompressionFormat
		//   is the authoritative source on whether something is a PNG or not.
		// - In between, for a while after CompressionFormat was introduced, a bug meant that textures that were flagged 
		//   as !bPNGCompressed, had their compression format set to PNG, but did not actually contain compressed data. Fix these up.
		//   this bug only existed up to version TextureSourceVirtualization, but it could be carried forward to later asset versions
		//   until this fixup was added
		//
		// Now, the separate bPNGCompressed is gone (to avoid further desyncs like this) and we make sure
		// that CompressionFormat always matches the contents.	

		if (Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) < FUE5MainStreamObjectVersion::VolumetricCloudReflectionSampleCountDefaultUpdate
			&& !GetPartial<FTextureBuildData>().Source.bPNGCompressed_DEPRECATED
			&& GetPartial<FTextureBuildData>().Source.CompressionFormat == TSCF_PNG)
		{
			UE_LOGF(LogTexture, Display, "Texture \"%ls\" has CompressionFormat=PNG but not bPNGCompressed, assuming texture is actually uncompressed.", *GetPathName());
			GetPartial<FTextureBuildData>().Source.CompressionFormat = TSCF_None;
		}

		if ( GetPartial<FTextureBuildData>().Source.bPNGCompressed_DEPRECATED )
		{
			if ( GetPartial<FTextureBuildData>().Source.CompressionFormat == TSCF_None )
			{
				// loaded with deprecated "bPNGCompressed" (but not the newer CompressionFormat)
				// change to CompressionFormat PNG
				// this is expected on assets older than the CompressionFormat field
				GetPartial<FTextureBuildData>().Source.CompressionFormat = TSCF_PNG;
			}
			else if ( GetPartial<FTextureBuildData>().Source.CompressionFormat != TSCF_PNG )
			{
				UE_LOGF(LogTexture, Warning, "Texture \"%ls\" has CompressionFormat=%d=%ls with bPNGCompressed, ignoring bPNGCompressed.", 
					*GetPathName(), (int)GetPartial<FTextureBuildData>().Source.CompressionFormat, *GetPartial<FTextureBuildData>().Source.GetSourceCompressionAsString() );
			}
		}
		
		// bPNGCompressed_DEPRECATED is not kept in sync with CompressionFormat any more, do not check it after this point
		GetPartial<FTextureBuildData>().Source.bPNGCompressed_DEPRECATED = false;

		if ( GetPartial<FTextureBuildData>().Source.GetFormat() == TSF_RGBA8_DEPRECATED
			|| GetPartial<FTextureBuildData>().Source.GetFormat() == TSF_RGBE8_DEPRECATED )
		{
			// ensure that later code doesn't ever see the _DEPRECATED formats

			// needs RB swap
			// force BulkData to become resident
			// do the swap on the bits
			// change format to swapped version
			// these formats are incredibly rare and old
			// just warn and change the enum but don't swap the bits
			// will appear RB swapped until reimported
			UE_LOGF(LogTexture, Warning, "TextureSource is a deprecated RB swapped format, needs reimport!: %ls", *GetPathName());
		
			for(int i=0;i<GetPartial<FTextureBuildData>().Source.LayerFormat.Num();i++)
			{
				if ( GetPartial<FTextureBuildData>().Source.LayerFormat[i] == TSF_RGBA8_DEPRECATED )
				{
					GetPartial<FTextureBuildData>().Source.LayerFormat[i] = TSF_BGRA8;
				}
				else if ( GetPartial<FTextureBuildData>().Source.LayerFormat[i] == TSF_RGBE8_DEPRECATED )
				{
					GetPartial<FTextureBuildData>().Source.LayerFormat[i] = TSF_BGRE8;
				}
			}
		}

		// CTM_MAX is mis-named, it's actually one higher than the maximum valid value
		if ( (uint32)GetPartial<FTextureBuildData>().CompositeTextureMode >= (uint32)CTM_MAX )
		{
			UE_LOGF(LogTexture, Warning, "CompositeTextureMode was invalid in uasset, disabled.  Fix content and re-save : %ls", *GetPathName());
			
			GetPartial<FTextureBuildData>().CompositeTextureMode = CTM_Disabled;
		}

		if ( (uint32)LODGroup >= (uint32)TEXTUREGROUP_MAX )
		{
			UE_LOGF(LogTexture, Warning, "LODGroup was invalid in uasset [%d vs num=%d], changled to 0.  Fix content and re-save : %ls", 
				(int)LODGroup,(int)TEXTUREGROUP_MAX,*GetPathName());
			
			LODGroup = (TextureGroup)0;
		}
	}

	GetPartial<FTextureBuildData>().NotifyIfCompositeTextureChanged();
#endif // #if WITH_EDITORONLY_DATA
}

#if WITH_EDITORONLY_DATA
void UTexture::AppendToClassSchema(FAppendToClassSchemaContext& Context)
{
	Super::AppendToClassSchema(Context);

	// IsEnableLegacyAlphaCoverageThresholdScaling affects upgrades executed in Serialize, so include it in the ClassSchema
	uint8 LegacyScalingBool = IsEnableLegacyAlphaCoverageThresholdScaling();
	Context.Update(&LegacyScalingBool, sizeof(LegacyScalingBool));
}

#endif // #if WITH_EDITORONLY_DATA

void UTexture::PostInitProperties()
{
#if WITH_EDITORONLY_DATA
	// this was set in the constructor :
	// but it can be stomped from the archetype in duplication
	// re-set it now :
	//check( Source.Owner == this );
	GetPartial<FTextureBuildData>().Source.SetOwner(this);

	if (!HasAnyFlags(RF_ClassDefaultObject | RF_NeedLoad))
	{
		// this is for textures that are not being loaded
		// eg. created from code, eg. lightmaps
		// we want them to go ahead and use the latest oodle sdk, since their content is new anyway
		UpdateOodleTextureSdkVersionToLatest();
	}
#endif
	Super::PostInitProperties();
}

void UTexture::PostLoad()
{
	Super::PostLoad();

#if UE_WITH_TEXTURE_USAGE_CSV_STATS
	if (!IsTemplate() && HasAnyFlags(RF_WasLoaded) && UE::TextureUsageCsvStats::IsEnabled())
	{
		UE::TextureUsageCsvStats::OnTextureLoaded(this);
	}
#endif

#if WITH_EDITORONLY_DATA
	///for testing, bump all loaded textures up to latest Oodle Texture Sdk ver:
	//UpdateOodleTextureSdkVersionToLatest();
#endif

	if (IsCookPlatformTilingDisabled(static_cast<ITargetPlatformSettings*>(nullptr))) // nullptr TargetPlatform means it will use UDeviceProfileManager::Get().GetActiveProfile() to get the tiling settings
	{
		// The texture was not processed/tiled during cook, so it has to be tiled when uploaded to the GPU if necessary
		bNotOfflineProcessed = true;
	}

	if( !IsTemplate() )
	{
		// The texture will be cached by the cubemap it is contained within on consoles.
		UTextureCube* CubeMap = Cast<UTextureCube>(GetOuter());
		if (CubeMap == NULL)
		{
			// Recreate the texture's resource.
			UpdateResource();
		}
	}
}

void UTexture::BeginFinalReleaseResource()
{
	check(!bAsyncResourceReleaseHasBeenStarted);
	// Send the rendering thread a release message for the texture's resource.
	if (GetResource())
	{
		ReleaseResource();
	}
	if (TextureReference.IsInitialized_GameThread())
	{
		TextureReference.BeginRelease_GameThread();
	}
	ReleaseFence.BeginFence();
	// Keep track that we already kicked off the async release.
	bAsyncResourceReleaseHasBeenStarted = true;
}


void UTexture::BeginDestroy()
{
	Super::BeginDestroy();

#if UE_WITH_TEXTURE_USAGE_CSV_STATS
	// Mirror of the PostLoad registration: only textures that were loaded AND post-loaded, so objects destroyed mid-load are never unregistered.
	if (!IsTemplate() && HasAnyFlags(RF_WasLoaded) && !HasAnyFlags(RF_NeedPostLoad) && UE::TextureUsageCsvStats::IsEnabled())
	{
		UE::TextureUsageCsvStats::OnTextureDestroyed(this);
	}
#endif

	if (!HasPendingInitOrStreaming())
	{
		BeginFinalReleaseResource();
	}

#if WITH_EDITOR
	// The object cache needs to be notified when we're getting destroyed
	FObjectCacheEventSink::NotifyCompositeTextureChanged_Concurrent(this);
#endif
}

bool UTexture::IsReadyForFinishDestroy()
{
#if WITH_EDITOR
	// We're being garbage collected and might still have async tasks pending
	if (!TryCancelCachePlatformData())
	{
		return false;
	}
#endif

	if (!Super::IsReadyForFinishDestroy())
	{
		return false;
	}
	if (!bAsyncResourceReleaseHasBeenStarted)
	{
		BeginFinalReleaseResource();
	}
	return ReleaseFence.IsFenceComplete();
}

void UTexture::FinishDestroy()
{
	Super::FinishDestroy();

	check(!bAsyncResourceReleaseHasBeenStarted || ReleaseFence.IsFenceComplete());
	check(TextureReference.IsInitialized_GameThread() == false);

	check(PrivateResource == nullptr);
	check(PrivateResourceRenderThread == nullptr);

	CleanupCachedRunningPlatformData();
#if WITH_EDITOR
	if (!GExitPurge)
	{
		ClearAllCachedCookedPlatformData();
	}
#endif
}

#if WITH_EDITOR
class FTextureDeterminismHelper : public UE::Cook::IDeterminismHelper
{
public:
	FTextureDeterminismHelper(UTexture* InTexture)
		: Texture(InTexture)
	{
	}

	virtual void ConstructDiagnostics(UE::Cook::IDeterminismConstructDiagnosticsContext& Context) override
	{
		FCbWriter Writer;
		if (!UE::TextureBuildUtilities::TryWriteCookDeterminismDiagnostics(
			Writer, Texture, Context.GetTargetPlatform()))
		{
			return;
		}

		Context.AddDiagnostic("UTexture", Writer.Save());
	}

private:
	UTexture* Texture;
};
#endif

void UTexture::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	PreSaveEvent.Broadcast(this);

	Super::PreSave(ObjectSaveContext);

#if WITH_EDITOR

	// Ensure that compilation has finished before saving the package
	// otherwise async compilation might try to read the bulkdata
	// while it's being serialized to the package.
	// This also needs to happen before the source is modified below
	// because it invalidates the texture build due to source hash change
	// and could cause another build to be triggered during PostCompilation
	// causing reentrancy problems.
	// We also block on other textures that use us as a composite.
	BlockOnAnyAsyncBuildIncludingCompositeTextures(this);

	bool bIsAutosaving = GEngine && GEngine->IsAutosaving();
	if (!bIsAutosaving && !ObjectSaveContext.IsProceduralSave())
	{
		GWarn->StatusUpdate(0, 0, FText::Format(NSLOCTEXT("UnrealEd", "SavingPackage_CompressingSourceArt", "Compressing source art for texture:  {0}"), FText::FromString(GetName())));
		GetPartial<FTextureBuildData>().Source.Compress();
	}
	
	if (GetPartial<FTextureBuildData>().DeferCompression)
	{
		GWarn->StatusUpdate( 0, 0, FText::Format( NSLOCTEXT("UnrealEd", "SavingPackage_CompressingTexture", "Compressing texture:  {0}"), FText::FromString(GetName()) ) );
		GetPartial<FTextureBuildData>().DeferCompression = false;
		UpdateResource();
	}

	if (ObjectSaveContext.IsDeterminismDebug())
	{
		ObjectSaveContext.RegisterDeterminismHelper(new FTextureDeterminismHelper(this));
	}
#endif // #if WITH_EDITOR
}

#if WITH_EDITORONLY_DATA
void UTexture::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	if (GetPartial<FTextureImportData>().AssetImportData)
	{
		Context.AddTag( FAssetRegistryTag(SourceFileTagName(), GetPartial<FTextureImportData>().AssetImportData->GetSourceData().ToJson(), FAssetRegistryTag::TT_Hidden) );
	}

	Context.AddTag(FAssetRegistryTag("SourceCompression", GetPartial<FTextureBuildData>().Source.GetSourceCompressionAsString(), FAssetRegistryTag::TT_Alphabetical));

	Context.AddTag(FAssetRegistryTag("SourceFormat", 
		StaticEnum<ETextureSourceFormat>()->GetDisplayNameTextByValue(GetPartial<FTextureBuildData>().Source.GetFormat()).ToString(),
		FAssetRegistryTag::TT_Alphabetical));
	
	Context.AddTag(FAssetRegistryTag("IsSourceValid", GetPartial<FTextureBuildData>().Source.IsValid() ? TEXT("True") : TEXT("False"), FAssetRegistryTag::TT_Alphabetical));

#if WITH_EDITORONLY_DATA
	const FString PowerOfTwoModeStr = StaticEnum<ETexturePowerOfTwoSetting::Type>()->GetNameStringByValue(static_cast<int64>(GetPartial<FTextureBuildData>().PowerOfTwoMode));
	Context.AddTag(FAssetRegistryTag("PowerOfTwoMode", *PowerOfTwoModeStr, FAssetRegistryTag::TT_Alphabetical));
	const FString MipGenSettingsStr = StaticEnum<TextureMipGenSettings>()->GetNameStringByValue(static_cast<int64>(GetPartial<FTextureBuildData>().MipGenSettings));
	Context.AddTag(FAssetRegistryTag("MipGenSettings", *MipGenSettingsStr, FAssetRegistryTag::TT_Alphabetical));
	Context.AddTag(FAssetRegistryTag("MaxTextureSize", FString::FromInt(GetPartial<FTextureBuildData>().MaxTextureSize), FAssetRegistryTag::TT_Numerical));
#endif

	Super::GetAssetRegistryTags(Context);
}
#endif

#if WITH_EDITOR
void UTexture::GetAssetRegistryTagMetadata(TMap<FName, FAssetRegistryTagMetadata>& OutMetadata) const
{
	Super::GetAssetRegistryTagMetadata(OutMetadata);

	OutMetadata.Add("SourceCompression",
		FAssetRegistryTagMetadata()
			.SetDisplayName(NSLOCTEXT("UTexture", "SourceCompression_Label", "Source Compression"))
		);

	OutMetadata.Add("SourceFormat",
		FAssetRegistryTagMetadata()
			.SetDisplayName(NSLOCTEXT("UTexture", "SourceFormat_Label", "Source Format"))
		);

	OutMetadata.Add("IsSourceValid",
		FAssetRegistryTagMetadata()
			.SetDisplayName(NSLOCTEXT("UTexture", "IsSourceValid_Label", "Is Source Valid"))
		);

	OutMetadata.Add("PowerOfTwoMode",
		FAssetRegistryTagMetadata()
			.SetDisplayName(NSLOCTEXT("UTexture", "PowerOfTwoMode_Label", "Power Of Two Mode"))
		);

	OutMetadata.Add("MipGenSettings",
		FAssetRegistryTagMetadata()
			.SetDisplayName(NSLOCTEXT("UTexture", "MipGenSettings_Label", "Mip Gen Settings"))
		);

	OutMetadata.Add("MaxTextureSize",
		FAssetRegistryTagMetadata()
			.SetDisplayName(NSLOCTEXT("UTexture", "MaxTextureSize_Label", "Max Texture Size"))
		);
}
#endif

FIoFilenameHash UTexture::GetMipIoFilenameHash(const int32 MipIndex) const
{
	FTexturePlatformData** PlatformData = const_cast<UTexture*>(this)->GetRunningPlatformData();
	if (PlatformData && *PlatformData)
	{
		const TIndirectArray<struct FTexture2DMipMap>& PlatformMips = (*PlatformData)->Mips;
		if (PlatformMips.IsValidIndex(MipIndex))
		{
			return PlatformMips[MipIndex].BulkData.GetIoFilenameHash();
		}
	}
	return INVALID_IO_FILENAME_HASH;
}

bool UTexture::DoesMipDataExist(const int32 MipIndex) const
{
	FTexturePlatformData** PlatformData = const_cast<UTexture*>(this)->GetRunningPlatformData();
	if (PlatformData && *PlatformData)
	{
		const TIndirectArray<struct FTexture2DMipMap>& PlatformMips = (*PlatformData)->Mips;
		if (PlatformMips.IsValidIndex(MipIndex))
		{
			return PlatformMips[MipIndex].BulkData.DoesExist();
		}
	}
	return false;
}

bool UTexture::HasPendingRenderResourceInitialization() const
{
	return GetResource() && !GetResource()->IsInitialized();
}

float UTexture::GetLastRenderTimeForStreaming() const
{
	float LastRenderTime = -FLT_MAX;
	if (GetResource())
	{
		// The last render time is the last time the resource was directly bound or the last
		// time the texture reference was cached in a resource table, whichever was later.
		LastRenderTime = FMath::Max<double>(GetResource()->LastRenderTime,TextureReference.GetLastRenderTime());
	}
	return LastRenderTime;
}

void UTexture::InvalidateLastRenderTimeForStreaming()
{
	if (GetResource())
	{
		GetResource()->LastRenderTime = -FLT_MAX;
	}
	TextureReference.InvalidateLastRenderTime();
}


bool UTexture::ShouldMipLevelsBeForcedResident() const
{
	if (LODGroup == TEXTUREGROUP_Skybox || Super::ShouldMipLevelsBeForcedResident())
	{
		return true;
	}
	return false;
}

void UTexture::CancelPendingTextureStreaming()
{
	for( TObjectIterator<UTexture> It; It; ++It )
	{
		UTexture* CurrentTexture = *It;
		CurrentTexture->CancelPendingStreamingRequest();
	}

	// No need to call FlushResourceStreaming(), since calling CancelPendingMipChangeRequest has an immediate effect.
}

float UTexture::GetAverageBrightness(bool bIgnoreTrueBlack, bool bUseGrayscale)
{
	// Indicate the action was not performed...
	return -1.0f;
}

/** Helper functions for text output of texture properties... */
#ifndef CASE_ENUM_TO_TEXT
#define CASE_ENUM_TO_TEXT(txt) case txt: return TEXT(#txt);
#endif

#ifndef TEXT_TO_ENUM
#define TEXT_TO_ENUM(eVal, txt)		if (FCString::Stricmp(TEXT(#eVal), txt) == 0)	return eVal;
#endif

const TCHAR* UTexture::GetTextureGroupString(TextureGroup InGroup)
{
	switch (InGroup)
	{
		FOREACH_ENUM_TEXTUREGROUP(CASE_ENUM_TO_TEXT)
	}

	return TEXT("TEXTUREGROUP_World");
}

const TCHAR* UTexture::GetMipGenSettingsString(TextureMipGenSettings InEnum)
{
	switch(InEnum)
	{
		default:
		FOREACH_ENUM_TEXTUREMIPGENSETTINGS(CASE_ENUM_TO_TEXT)
	}
}

TextureMipGenSettings UTexture::GetMipGenSettingsFromString(const TCHAR* InStr, bool bTextureGroup)
{
#define TEXT_TO_MIPGENSETTINGS(m) TEXT_TO_ENUM(m, InStr);
	FOREACH_ENUM_TEXTUREMIPGENSETTINGS(TEXT_TO_MIPGENSETTINGS)
#undef TEXT_TO_MIPGENSETTINGS

	// default for TextureGroup and Texture is different
	return bTextureGroup ? TMGS_SimpleAverage : TMGS_FromTextureGroup;
}

bool UTexture::IsCookPlatformTilingDisabled(const ITargetPlatformSettings* TargetPlatformSettings) const
{
	if (const UTextureMipDataProviderFactory* MipProvider = const_cast<UTexture*>(this)->GetAssetUserData<UTextureMipDataProviderFactory>())
	{
		if (!MipProvider->ShouldAllowPlatformTiling(this))
		{
			return true;
		}
	}

	if (CookPlatformTilingSettings.GetValue() == TextureCookPlatformTilingSettings::TCPTS_FromTextureGroup)
	{
		const UTextureLODSettings* TextureLODSettings = nullptr;

		if (TargetPlatformSettings)
		{
			TextureLODSettings = &TargetPlatformSettings->GetTextureLODSettings();
		}
		else
		{
			TextureLODSettings = UDeviceProfileManager::Get().GetActiveProfile()->GetTextureLODSettings();

			if (!TextureLODSettings)
			{
				return false;
			}
		}

		check(TextureLODSettings);

		checkf(LODGroup < TextureLODSettings->TextureLODGroups.Num(), 
			TEXT("A texture had passed a bad LODGroup to UTexture::IsCookPlatformTilingDisabled (%d, out of %d groups). The texture name is '%s'."), 
			EnumToUnderlyingType(LODGroup), TextureLODSettings->TextureLODGroups.Num(), *GetPathName());

		return TextureLODSettings->TextureLODGroups[LODGroup].CookPlatformTilingDisabled;
	}

	return CookPlatformTilingSettings.GetValue() == TextureCookPlatformTilingSettings::TCPTS_DoNotTile;
}

bool UTexture::IsCookPlatformTilingDisabled(const ITargetPlatform* TargetPlatform) const
{
	return IsCookPlatformTilingDisabled(TargetPlatform ? TargetPlatform->GetTargetPlatformSettings(): static_cast<ITargetPlatformSettings*>(nullptr));
}

#if WITH_EDITORONLY_DATA
static FGuid MakeLightingGuidFromFullName(const UTexture& Texture)
{
	// Compute a 128-bit hash based on the texture name and use that as a GUID.
	FTCHARToUTF8 Converted(*Texture.GetFullName());
	FMD5 MD5Gen;
	MD5Gen.Update((const uint8*)Converted.Get(), Converted.Length());
	uint32 Digest[4];
	MD5Gen.Final((uint8*)Digest);

	// FGuid::NewGuid() creates a version 4 UUID (at least on Windows), which will have the top 4 bits of the
	// second field set to 0100. We'll set the top bit to 1 in the GUID we create, to ensure that we can never
	// have a collision with textures which use implicitly generated GUIDs.
	Digest[1] |= 0x80000000;
	return FGuid(Digest[0], Digest[1], Digest[2], Digest[3]);
}
#endif // WITH_EDITORONLY_DATA

void UTexture::SetDeterministicLightingGuid()
{
#if WITH_EDITORONLY_DATA
	LightingGuid = MakeLightingGuidFromFullName(*this);
#else
	LightingGuid = FGuid(0, 0, 0, 0);
#endif // WITH_EDITORONLY_DATA
}

#if WITH_EDITORONLY_DATA
FGuid UTexture::BuildLightingGuid()
{
	// A cooked texture's guid only links it to the build data produced by the same cook, and cooked bytes must not
	// vary between runs, so while cooking derive it from the full name. The editor keeps minting a fresh guid on
	// every edit because dependent streaming and lighting data relies on the change to invalidate.
	if (IsRunningCookCommandlet())
	{
		return MakeLightingGuidFromFullName(*this);
	}

	return FGuid::NewGuid();
}
#endif

UEnum* UTexture::GetPixelFormatEnum()
{
	// Lookup the pixel format enum so that the pixel format can be serialized by name.
	static UEnum* PixelFormatEnum = nullptr;
	if (PixelFormatEnum == nullptr)
	{
		FTopLevelAssetPath PixelFormatEnumPath(TEXT("/Script/CoreUObject"), TEXT("EPixelFormat"));
		check(IsInGameThread());
		PixelFormatEnum = FindObject<UEnum>(PixelFormatEnumPath);
		check(PixelFormatEnum);
	}
	return PixelFormatEnum;
}

void UTexture::PostCDOContruct()
{
	GetPixelFormatEnum();
}

bool UTexture::ForceUpdateTextureStreaming()
{
	if (!IStreamingManager::HasShutdown())
	{
/*
		// I'm not sure what the scope of this "ForceUpdate" is supposed to be
		// but if you are trying to account for config changes that can change LODBias in Editor
		// then that means the NumMips in the cached FStreamableRenderResourceState may have changed
		// and they all need to be reset

#if WITH_EDITOR
		for( TObjectIterator<UTexture2D> It; It; ++It )
		{
			UTexture* Texture = *It;

			fill the 
			FStreamableTextureResource::State
			by re-calling
			Texture->GetResourcePostInitState();
		}
#endif // #if WITH_EDITOR
*/

		// Make sure we iterate over all textures by setting it to high value.
		IStreamingManager::Get().SetNumIterationsForNextFrame( 100 );
		// Update resource streaming with updated texture LOD bias/ max texture mip count.
		IStreamingManager::Get().UpdateResourceStreaming( 0 );
		// Block till requests are finished.
		IStreamingManager::Get().BlockTillAllRequestsFinished();
	}

	return true;
}

void UTexture::AddAssetUserData(UAssetUserData* InUserData)
{
	if (InUserData != NULL)
	{
		UAssetUserData* ExistingData = GetAssetUserDataOfClass(InUserData->GetClass());
		if (ExistingData != NULL)
		{
			AssetUserData.Remove(ExistingData);
		}
		AssetUserData.Add(InUserData);
	}
}

UAssetUserData* UTexture::GetAssetUserDataOfClass(TSubclassOf<UAssetUserData> InUserDataClass)
{
	for (int32 DataIdx = 0; DataIdx < AssetUserData.Num(); DataIdx++)
	{
		UAssetUserData* Datum = AssetUserData[DataIdx];
		if (Datum != NULL && Datum->IsA(InUserDataClass))
		{
			return Datum;
		}
	}
	return NULL;
}

void UTexture::RemoveUserDataOfClass(TSubclassOf<UAssetUserData> InUserDataClass)
{
	for (int32 DataIdx = 0; DataIdx < AssetUserData.Num(); DataIdx++)
	{
		UAssetUserData* Datum = AssetUserData[DataIdx];
		if (Datum != NULL && Datum->IsA(InUserDataClass))
		{
			AssetUserData.RemoveAt(DataIdx);
			return;
		}
	}
}

const TArray<UAssetUserData*>* UTexture::GetAssetUserDataArray() const
{
	return &ToRawPtrTArrayUnsafe(AssetUserData);
}


bool UTexture::IsPossibleToStream() const
{
	// user flags requesting non-streaming :
	if ( NeverStream || LODGroup == TEXTUREGROUP_UI )
	{
		return false;
	}

	// we can only stream pow2 textures at the moment, check for that :

	if ( FApp::CanEverRender() ) // don't do this branch during Cook
	{
		// previously NeverStream was always set in the Editor for nonpow2 textures
		// now it is only set if user wants it
		// but nonpow2 textures must still not stream, so detect it here on the cooked data :
		FTexturePlatformData** PtrPlatformData = const_cast<UTexture *>(this)->GetRunningPlatformData();
		if ( PtrPlatformData && *PtrPlatformData )
		{
			FTexturePlatformData * PlatformData = *PtrPlatformData;

			bool bIsAsyncWorkComplete = true;
			#if WITH_EDITOR
			bIsAsyncWorkComplete = PlatformData->IsAsyncWorkComplete() && ! IsDefaultTexture();
			#endif

			// PlatformData->Mips.Num() == 0 during Cook
			if( bIsAsyncWorkComplete && PlatformData->Mips.Num() > 0 )
			{
				if ( PlatformData->Mips.Num() == 1 )
				{
					return false;
				}

				uint32 SizeX = PlatformData->SizeX;
				uint32 SizeY = PlatformData->SizeY;
				uint32 SizeZ = PlatformData->GetNumSlices(); // == 6 for cubes
				if ( !FMath::IsPowerOfTwo(SizeX) || !FMath::IsPowerOfTwo(SizeY) )
				{
					return false;
				}
				if ( GetTextureClass() == ETextureClass::Volume && !FMath::IsPowerOfTwo(SizeZ) )
				{
					// Arrays can stream with no constraint on SizeZ
					return false;
				}
			}
		}
	}

	#if WITH_EDITORONLY_DATA
	if (!GetOutermost()->HasAnyPackageFlags(PKG_FilterEditorOnly))
	{
		// MipGenSettings is WITH_EDITORONLY_DATA, if we touch it here without checking we always get default values rather than
		// what users specified
		if ( GetPartial<FTextureBuildData>().MipGenSettings == TMGS_NoMipmaps ) 
		{
			return false;
		}
	}

	// VirtualTextureStreaming can be true here and we will still stream if VT is disabled
	
	if ( GetPartial<FTextureBuildData>().Source.IsValid() )
	{
		// turn off streaming for non-pow2 sources :

		// note: this replicates the legacy logic, but it is not actually correct
		//	for example it does not account for options like ResizeToSpecific
		// more correct would be to use GetBuiltTextureSize here.

		// AreAllBlocksPowerOfTwo only checks XY :
		bool bIsPowerOfTwo = GetPartial<FTextureBuildData>().Source.AreAllBlocksPowerOfTwo();
		if ( ! FMath::IsPowerOfTwo(GetPartial<FTextureBuildData>().Source.GetVolumeSizeZ()) )
		{
			bIsPowerOfTwo = false;
		}
		if ( GetPartial<FTextureBuildData>().PowerOfTwoMode != ETexturePowerOfTwoSetting::None )
		{
			bIsPowerOfTwo = true;
			// @@ not correct for ETexturePowerOfTwoSetting::ResizeToSpecificResolution
		}
		if ( GetPartial<FTextureBuildData>().Source.IsLongLatCubemap() )
		{
			// longlat cube always generates pow2 output
			bIsPowerOfTwo = true;
		}
		if ( ! bIsPowerOfTwo )
		{
			return false;
		}
	}
	#endif

	return true;
}

#if WITH_EDITOR
bool UTexture::IsPossibleToStreamWhileSaving(const UPackage* SavingPackage) const
{
	// bIsCookedForEditor is the package's PKG_FilterEditorOnly at load time, which a save batch does not change.
	const UPackage* Package = GetOutermost();
	if (Package != SavingPackage && !Package->bIsCookedForEditor && GetPartial<FTextureBuildData>().MipGenSettings == TMGS_NoMipmaps)
	{
		return false;
	}
	return IsPossibleToStream();
}

// Based on target platform, returns whether texture is candidate to be streamed.
bool UTexture::IsCandidateForTextureStreamingOnPlatformDuringCook(const ITargetPlatform* InTargetPlatform, const UPackage* SavingPackage) const
{
	const bool bIsVirtualTextureStreaming = IsVirtualTexturingEnabled(InTargetPlatform) ? VirtualTextureStreaming : false;
	const bool bIsVirtualTextureStreamingWithNoPrefetching = bIsVirtualTextureStreaming && VirtualTexturePrefetchMips == 0;
	const bool bIsCandidateForTextureStreaming = InTargetPlatform->SupportsFeature(ETargetPlatformFeatures::TextureStreaming) && !bIsVirtualTextureStreamingWithNoPrefetching;

	if (bIsCandidateForTextureStreaming &&
		(SavingPackage ? IsPossibleToStreamWhileSaving(SavingPackage) : IsPossibleToStream()))
	{
		return true;
	}
	return false;
}
#endif


ETextureStreamingMethod UTexture::GetTextureStreamingMethod() const
{
	// returns the streaming method currently in use on this platform
	//	is not a general property of the texture
	//	can vary during texture lifetime (eg. PostInit streaming setup)

	if ( IsCurrentlyVirtualTextured() )
	{
		return TSM_VirtualStreamed;
	}
	else if ( IsStreamable() )
	{
		// StreamableRenderAsset.h
		// this will only be true after GetResourcePostInitState sets up lods
		//	see also IsPossibleToStream
		return TSM_Streamed;
	}
	else
	{
		return TSM_NotStreamed;
	}
}

FStreamableRenderResourceState UTexture::GetResourcePostInitState(const FTexturePlatformData* PlatformData, bool bAllowStreaming, int32 MinRequestMipCount, int32 MaxMipCount, bool bSkipCanBeLoaded) const
{
	// Async caching of PlatformData must be done before calling this
	//	if you call while async CachePlatformData is in progress, you get garbage out

	// "FullLODBias" is == NumCincematicMipLevels + also maybe drop mip LODBias
	//  the LODBias to drop mips is not added in cooked runs, because those mips have been already dropped
	//  it is added in non-cooked runs because they are still present but we are trying to pretend they are not there
	// "CinematicLODBias" is typically zero in cooked runs, = drop mip count in non-cooked runs

	int32 FullLODBias = CalculateLODBias(true);
	int32 CinematicLODBias = CalculateLODBias(false);
	check( FullLODBias >= CinematicLODBias );

	bool bTextureIsStreamable = IsPossibleToStream();

	int32 FullMipCount = PlatformData->Mips.Num();
	int32 NumOfNonOptionalMips = PlatformData->GetNumNonOptionalMips();
	int32 NumOfNonStreamingMips = PlatformData->GetNumNonStreamingMips(bTextureIsStreamable);
	int32 NumMipsInTail = PlatformData->GetNumMipsInTail();

	// Optional mips must be streaming mips :
	check( NumOfNonOptionalMips >= NumOfNonStreamingMips );
	// Mips in tail must be nonstreaming :
	check( NumOfNonStreamingMips >= NumMipsInTail );

	// Create the resource with a mip count limit taking in consideration the asset LODBias.
	// This ensures that the mip count stays constant when toggling asset streaming at runtime.
	
	const int32 ExpectedAssetLODBias = FMath::Clamp<int32>(CinematicLODBias, 0, FullMipCount - 1);
	// "ExpectedAssetLODBias" is the number of mips that would be dropped in cook
	//		in a cooked run, it is zero

	// in Editor the mips that will be dropped in cook are still present
	//	dropping them is simulated by treating them as streamable (even for textures that are NeverStream)
	if ( ExpectedAssetLODBias > 0 && ! bTextureIsStreamable )
	{
		// ExpectedAssetLODBias should be zero except in Editor builds
		//  but not sure that's actually true on non-Windows client platforms
		//check( ! FPlatformProperties::RequiresCookedData() ); 
		NumOfNonStreamingMips = FullMipCount - ExpectedAssetLODBias;
	}

	// GMaxTextureMipCount is for the current running RHI
	//  it may be lower than the number of mips we cooked (eg. on mobile)
	//	we must limit the number of mips to this count.
	const int32 MaxRuntimeMipCount = FMath::Min<int32>(GMaxTextureMipCount, FStreamableRenderResourceState::MAX_LOD_COUNT);

	int32 NumMips = FMath::Min<int32>( FullMipCount - ExpectedAssetLODBias, MaxRuntimeMipCount );
	// "NumMips" is the number of mips after drop LOD Bias
	//	 it should be the same in Editor and Runtime

	if (MaxMipCount > 0 && NumMips > MaxMipCount)
	{
		// MaxMipCount is almost always either 0 or == MaxRuntimeMipCount
		// one exception is :
		//	MobileReduceLoadedMips(NumMips);
		// which can cause an additional reduction of NumMips
		NumMips = MaxMipCount;
	}
	
	// don't allow less than NumOfNonStreamingMips :
	if ( NumMips < NumOfNonStreamingMips )
	{
		// if NumMips went under NumOfNonStreamingMips due to ExpectedAssetLODBias
		//  then force it back up
		// but if it went under due to MaxRuntimeMipCount
		// then that's a problem

		if ( NumOfNonStreamingMips > MaxRuntimeMipCount )
		{
			// this should never happen on a PC platform, only on mobile
			// in that case streaming in the "nonstreaming" may actually be okay
			// in the old code, this was expected behavior, let the MaxRuntimeMipCount trump the NonStreaming constraint
			// in new code (with RequiredBlock4Alignment) we do not expect to see this any more, so warn :
			UE_LOGF(LogTexture, Warning, "NumOfNonStreamingMips > MaxRuntimeMipCount. (%ls)", *GetName());
			NumOfNonStreamingMips = MaxRuntimeMipCount;
		}

		NumMips = NumOfNonStreamingMips;
	}

	check( NumMips >= NumMipsInTail );
	
	if ( NumOfNonStreamingMips == NumMips )
	{
		bTextureIsStreamable = false;
	}

	const int32 AssetMipIdxForResourceFirstMip = FullMipCount - NumMips;

	bool bMakeStreamable = false;
	int32 NumRequestedMips = 0;
	
#if PLATFORM_SUPPORTS_TEXTURE_STREAMING
	if ( bTextureIsStreamable )
	{
		bool bWillProvideMipDataWithoutDisk = false;

		// Check if any of the CustomMipData providers associated with this texture can provide mip data even without DDC or disk,
		// if so, enable streaming for this texture
		for (UAssetUserData* UserData : AssetUserData)
		{
			UTextureMipDataProviderFactory* CustomMipDataProviderFactory = Cast<UTextureMipDataProviderFactory>(UserData);
			if (CustomMipDataProviderFactory)
			{
				bWillProvideMipDataWithoutDisk = CustomMipDataProviderFactory->WillProvideMipDataWithoutDisk();
				if (bWillProvideMipDataWithoutDisk)
				{
					break;
				}
			}
		}

		if (bAllowStreaming &&
			(bSkipCanBeLoaded || PlatformData->CanBeLoaded() || bWillProvideMipDataWithoutDisk))
		{
			bMakeStreamable  = true;
		}
	}
#endif

	if ( ! bTextureIsStreamable )
	{
		// in Editor , NumOfNonStreamingMips may not be all mips
		// but once we cook it will be
		// so check this early to make behavior consistent
		NumRequestedMips = NumMips;
	}
	else if (bMakeStreamable && IStreamingManager::Get().IsRenderAssetStreamingEnabled(EStreamableRenderAssetType::Texture))
	{
		NumRequestedMips = NumOfNonStreamingMips;
	}
	else
	{
		// we are not streaming (bMakeStreamable is false)
		// but this may select a mip below the top mip
		// (due to cinematic lod bias)
		// but only if the texture itself is streamable

		// Adjust CachedLODBias so that it takes into account FStreamableRenderResourceState::AssetLODBias.
		const int32 ResourceLODBias = FMath::Max<int32>(0, FullLODBias - AssetMipIdxForResourceFirstMip);
		//  ResourceLODBias almost always == NumCinematicMipLevels, unless you hit the MaxRuntimeMipCount clamp in NumMips

		// Bias is not allowed to shrink the mip count below NumOfNonStreamingMips.
		NumRequestedMips = FMath::Max<int32>(NumMips - ResourceLODBias, NumOfNonStreamingMips);

		// If trying to load optional mips, check if the first resource mip is available.
		if (NumRequestedMips > NumOfNonOptionalMips && !DoesMipDataExist(AssetMipIdxForResourceFirstMip))
		{
			NumRequestedMips = NumOfNonOptionalMips;
		}
	}

	// @todo Oodle : this looks like a bug; did it mean to be MinRequestMipCount <= NumMips ?
	// typically MinRequestMipCount == 0
	// the only place it's not zero is from UTexture2D::CreateResource from existing resource mem, where MinRequestMipCount is == NumMips
	// but in that case it is ignored here because this branches on < instead of <=
	if ( NumRequestedMips < MinRequestMipCount && MinRequestMipCount < NumMips )
	{
		// as written with < instead of <= this branch is not used

		NumRequestedMips = MinRequestMipCount;
	}

	check( NumOfNonStreamingMips <= NumMips );
	check( NumRequestedMips <= NumMips );
	check( NumRequestedMips >= NumOfNonStreamingMips );

	FStreamableRenderResourceState PostInitState;
	PostInitState.bSupportsStreaming = bMakeStreamable;
	PostInitState.NumNonStreamingLODs = (uint8)NumOfNonStreamingMips;
	PostInitState.NumNonOptionalLODs = (uint8) FMath::Min<int32>(NumOfNonOptionalMips,NumMips);
	PostInitState.MaxNumLODs = (uint8)NumMips;
	PostInitState.AssetLODBias = (uint8)AssetMipIdxForResourceFirstMip;
	PostInitState.NumResidentLODs = (uint8)NumRequestedMips;
	PostInitState.NumRequestedLODs = (uint8)NumRequestedMips;

	return PostInitState;
}

#if WITH_EDITOR

// GetMaximumDimension is for current texture type (cube/2d/vol)
// and on the current RHI
uint32 UTexture::GetMaximumDimension() const
{
	// the various virtual implementations of this wind up returning GRHIGlobals.MaxCubeTextureDimensions etc.
	//
	// BEWARE : this can be higher than GetMaximumDimensionOfNonVT() , but you don't actually want that!
	//	probably this should be doing Min(GetMaximumDimensionOfNonVT,*) here so that values over GetMaximumDimensionOfNonVT
	//	are never returned out of here
	// because it does not, you should always do that Min on the usage side

	// just assume anyone who doesn't implement this virtual is 2d
	return GetMax2DTextureDimension();
}

void UTexture::GetDefaultFormatSettings(FTextureFormatSettings& OutSettings) const
{
	OutSettings.CompressionSettings = CompressionSettings;
	OutSettings.CompressionNone = GetPartial<FTextureBuildData>().CompressionNone;
	OutSettings.CompressionNoAlpha = GetPartial<FTextureBuildData>().CompressionNoAlpha;
	OutSettings.CompressionForceAlpha = GetPartial<FTextureBuildData>().CompressionForceAlpha;
	OutSettings.CompressionYCoCg = CompressionYCoCg;
	OutSettings.SRGB = SRGB;
}

void UTexture::GetLayerFormatSettings(int32 LayerIndex, FTextureFormatSettings& OutSettings) const
{
#if WITH_EDITORONLY_DATA
	check( GetPartial<FTextureBuildData>().Source.Owner == this );
#endif

	check(LayerIndex >= 0);
	if (LayerIndex < GetPartial<FTextureBuildData>().LayerFormatSettings.Num())
	{
		OutSettings = GetPartial<FTextureBuildData>().LayerFormatSettings[LayerIndex];
	}
	else
	{
		GetDefaultFormatSettings(OutSettings);
	}
}

void UTexture::SetLayerFormatSettings(int32 LayerIndex, const FTextureFormatSettings& InSettings)
{
	check(LayerIndex >= 0);
	if (LayerIndex == 0 && GetPartial<FTextureBuildData>().LayerFormatSettings.Num() == 0)
	{
		// Apply layer0 settings directly to texture properties
		CompressionSettings = InSettings.CompressionSettings;
		GetPartial<FTextureBuildData>().CompressionNone = InSettings.CompressionNone;
		GetPartial<FTextureBuildData>().CompressionNoAlpha = InSettings.CompressionNoAlpha;
		GetPartial<FTextureBuildData>().CompressionForceAlpha = InSettings.CompressionForceAlpha;
		CompressionYCoCg = InSettings.CompressionYCoCg;
		SRGB = InSettings.SRGB;
	}
	else
	{
		if (LayerIndex >= GetPartial<FTextureBuildData>().LayerFormatSettings.Num())
		{
			FTextureFormatSettings DefaultSettings;
			GetDefaultFormatSettings(DefaultSettings);
			GetPartial<FTextureBuildData>().LayerFormatSettings.Reserve(LayerIndex + 1);
			while (LayerIndex >= GetPartial<FTextureBuildData>().LayerFormatSettings.Num())
			{
				GetPartial<FTextureBuildData>().LayerFormatSettings.Add(DefaultSettings);
			}
		}
		GetPartial<FTextureBuildData>().LayerFormatSettings[LayerIndex] = InSettings;

		// @todo Oodle : inconsistency in SetLayerFormatSettings(0) and possible bug?
		// should SetLayerFormatSettings(0,Settings) always set the base Texture properties?
		// if you call this when you have a LayerFormatSettings[] array, it does not
		// if you query via GetLayerFormatSettings(0) then these settings are seen
		//	but you just get them directly from the texture they are not!
	}
}

int32 UTexture::GetMaxTextureSize() const
{
	return GetPartial<FTextureBuildData>().MaxTextureSize;
}
#endif // #if WITH_EDITOR

bool UTexture::HasHDRSource(int32 LayerIndex) const
{
#if WITH_EDITOR
	return FTextureSource::IsHDR(GetPartial<FTextureBuildData>().Source.GetFormat(LayerIndex));
#else
	return false;
#endif // WITH_EDITOR
}

#if WITH_EDITORONLY_DATA
bool UTexture::UsesLegacyGamma() const
{
	return GetPartial<FTextureBuildData>().bUseLegacyGamma;
}

TextureMipGenSettings UTexture::GetMipGenSettings() const
{
	return GetPartial<FTextureBuildData>().MipGenSettings;
}
#endif

// GetMaximumDimensionOfNonVT is static
// not for current texture type, not for current RHI
int32 UTexture::GetMaximumDimensionOfNonVT()
{
	// 16384 limit ; larger must be VT
	check( MAX_TEXTURE_MIP_COUNT == 15 );
	// GMaxTextureMipCount is for the current RHI and GMaxTextureMipCount <= MAX_TEXTURE_MIP_COUNT
	return 16384;
}

extern FName GetLatestOodleTextureSdkVersion();
FName GetLatestOodleTextureSdkVersion()
{

#if WITH_EDITOR
	// don't use AlternateTextureCompression pref
	//	just explicitly ask for new Oodle
	// in theory we could look for a "TextureCompressionFormatWithVersion" setting
	//	but to do that we need a target platform, since it could defer by target and not be set for current at all
	// and here we need something global, not per-target
	const TCHAR * TextureCompressionFormat = TEXT("TextureFormatOodle");

	ITextureFormatModule * TextureFormatModule = FModuleManager::LoadModulePtr<ITextureFormatModule>(TextureCompressionFormat);

	// TextureFormatModule can be null if TextureFormatOodle is disabled in this project
	//  then we will return None, which is correct

	if ( TextureFormatModule )
	{
		ITextureFormat* TextureFormat = TextureFormatModule->GetTextureFormat();
					
		if ( TextureFormat )
		{	
		FName LatestSdkVersion = TextureFormat->GetLatestSdkVersion();
			
		return LatestSdkVersion;
	}
	}
#endif

	return NAME_None;
}

static FName CachedGetLatestOodleSdkVersion()
{
	static struct DoOnceGetLatestSdkVersion
	{
		FName Value;

		DoOnceGetLatestSdkVersion() : Value( GetLatestOodleTextureSdkVersion() )
		{
		}
	} Once;

	return Once.Value;
}

static FName ConditionalGetPrefixedFormat(FName TextureFormatName, const ITargetPlatformSettings* TargetPlatformSettings, bool bOodleTextureSdkVersionIsNone)
{
#if WITH_EDITOR

	// "TextureCompressionFormat" specifies the Oodle Texture plugin to use for textures with OodleTextureSdkVersion == None
	//		versioned textures always use TFO
	//		TextureCompressionFormat can specify a pre-TFO plugin if desired
	// 
	// if you want Oodle Texture encoding,
	// TextureCompressionFormat is required, TextureCompressionFormatWithVersion is optional

	FString TextureCompressionFormat;
	bool bHasFormat = TargetPlatformSettings->GetConfigSystem()->GetString(TEXT("AlternateTextureCompression"), TEXT("TextureCompressionFormat"), TextureCompressionFormat, GEngineIni);
	bHasFormat = bHasFormat && ! TextureCompressionFormat.IsEmpty();
	
	if ( bHasFormat )
	{
		if ( ! bOodleTextureSdkVersionIsNone )
		{
			//	new (optional) pref : TextureCompressionFormatWithVersion
			FString TextureCompressionFormatWithVersion;
			bool bHasFormatWithVersion = TargetPlatformSettings->GetConfigSystem()->GetString(TEXT("AlternateTextureCompression"), TEXT("TextureCompressionFormatWithVersion"), TextureCompressionFormatWithVersion, GEngineIni);
			bHasFormatWithVersion = bHasFormatWithVersion && ! TextureCompressionFormatWithVersion.IsEmpty();
			if ( bHasFormatWithVersion )
			{
				TextureCompressionFormat = TextureCompressionFormatWithVersion;
			}
			else
			{
				// if TextureCompressionFormatWithVersion is not set,
				// TextureCompressionFormatWithVersion is automatically set to "TextureFormatOodle"
				// new textures with version field will use TFO (if "TextureCompressionFormat" field exists)

				TextureCompressionFormat = TEXT("TextureFormatOodle");

				UE_CALL_ONCE( [&](){
					UE_LOGF(LogTexture, Verbose, "AlternateTextureCompression/TextureCompressionFormatWithVersion not specified, using %ls.", *TextureCompressionFormat);
				} );
			}
		}

		ITextureFormatModule * TextureFormatModule = FModuleManager::LoadModulePtr<ITextureFormatModule>(*TextureCompressionFormat);

		if ( TextureFormatModule )
		{
			ITextureFormat* TextureFormat = TextureFormatModule->GetTextureFormat();
					
			if ( TextureFormat )
			{
				FString FormatPrefix = TextureFormat->GetAlternateTextureFormatPrefix();
				check( ! FormatPrefix.IsEmpty() );
			
				FName NewFormatName(FormatPrefix + TextureFormatName.ToString());

				// check that prefixed name is one we support
				// only apply prefix if it is in list
				TArray<FName> SupportedFormats;
				TextureFormat->GetSupportedFormats(SupportedFormats);

				if (SupportedFormats.Contains(NewFormatName))
				{
					return NewFormatName;
				}
			}
			else
			{
				UE_CALL_ONCE( [&](){
						UE_LOGF(LogTexture, Warning, "AlternateTextureCompression specified, Module found, but no TextureFormat : %ls.", *TextureCompressionFormat);
				} );
			}
		}
		else
		{
			UE_CALL_ONCE( [&](){
				UE_LOGF(LogTexture, Warning, "AlternateTextureCompression specified but Module not found: %ls.", *TextureCompressionFormat);
			} );
		}
	}
#endif

	return TextureFormatName;
}
static FName ConditionalGetPrefixedFormat(FName TextureFormatName, const ITargetPlatform* TargetPlatform, bool bOodleTextureSdkVersionIsNone)
{
	return ConditionalGetPrefixedFormat(TextureFormatName, TargetPlatform->GetTargetPlatformSettings(), bOodleTextureSdkVersionIsNone);
}

void UTexture::GetBuiltTextureSize(const ITargetPlatformSettings* TargetPlatformSettings, const ITargetPlatformControls* TargetPlatformControls, int32 & OutSizeX, int32 & OutSizeY, int32& OutSizeZ ) const
{
	// @todo Oodle : verify against TextureCompressorModule
	// @todo Oodle : with cinematic mips or not? maybe add a bool arg
	
	int32 SizeX=0,SizeY=0,SizeZ=0;

#if WITH_EDITORONLY_DATA
	// TargetPlatformControls not currently used
	if ( GetPartial<FTextureBuildData>().Source.IsValid() && TargetPlatformSettings )
	{
		FIntPoint SourceSize = GetPartial<FTextureBuildData>().Source.GetLogicalSize();
		SizeX = SourceSize.X;
		SizeY = SourceSize.Y;
	
		SizeZ = GetPartial<FTextureBuildData>().Source.GetNumSlices();
		if ( GetPartial<FTextureBuildData>().Source.IsLongLatCubemap() )
		{
			SizeZ *= 6;
		}
	
		// Volumes mip down Z, other types don't
		ETextureClass TextureClass = GetTextureClass();
		bool bIsVolume = ( TextureClass == ETextureClass::Volume );
	
		UE::TextureBuildUtilities::GetPowerOfTwoTargetTextureSize(
			SizeX, SizeY, SizeZ,
			bIsVolume, GetPartial<FTextureBuildData>().PowerOfTwoMode, GetPartial<FTextureBuildData>().ResizeDuringBuildX, GetPartial<FTextureBuildData>().ResizeDuringBuildY,
			SizeX, SizeY, SizeZ);

		if (GetPartial<FTextureBuildData>().Source.IsLongLatCubemap())
		{
			SizeX = SizeY = UE::TextureBuildUtilities::ComputeLongLatCubemapExtents(SizeX, GetPartial<FTextureBuildData>().MaxTextureSize);
		}

		//we need to really have the actual top mip size of output platformdata
		//	(hence the LODBias check below)
		// trying to reproduce here exactly what TextureCompressor + serialization will do = brittle

		if ( GetPartial<FTextureBuildData>().MaxTextureSize != 0 )
		{
			while( SizeX > GetPartial<FTextureBuildData>().MaxTextureSize || SizeY > GetPartial<FTextureBuildData>().MaxTextureSize )
			{
				SizeX = FMath::Max(SizeX>>1,1);
				SizeY = FMath::Max(SizeY>>1,1);
				if ( bIsVolume )
				{
					SizeZ = FMath::Max(SizeZ>>1,1);
				}
			}
		}
	
		const bool bVirtualTextureStreaming = VirtualTextureStreaming && IsVirtualTexturingEnabled(TargetPlatformSettings);

		const UTextureLODSettings& LODSettings = TargetPlatformSettings->GetTextureLODSettings();
		const uint32 LODBiasNoCinematics = FMath::Max<int32>(LODSettings.CalculateLODBias(SizeX, SizeY, GetMinTextureSize(), GetMaxTextureSize(), LODGroup, LODBias, 0, GetPartial<FTextureBuildData>().MipGenSettings, bVirtualTextureStreaming, IsStreamable()), 0);
		SizeX = FMath::Max<int32>(SizeX >> LODBiasNoCinematics, 1);
		SizeY = FMath::Max<int32>(SizeY >> LODBiasNoCinematics, 1);
		if ( bIsVolume )
		{
			SizeZ = FMath::Max<int32>(SizeZ >> LODBiasNoCinematics, 1);
		}
	}
#endif // WITH_EDITORONLY_DATA

	if ( SizeX == 0 ) //-V547
	{
		// no Editor data
		//	can't support a query about arbitrary target platform
		//	must be a query of current running platform

		// note that using PlatformData size is not right in Editor
		//	because of the different way that LODBias acts in Editor vs cook (as a mip selection, not a size change)

		FTexturePlatformData ** PPlatformData = const_cast<UTexture *>(this)->GetRunningPlatformData();
		if ( PPlatformData && *PPlatformData )
		{
			SizeX = (*PPlatformData)->SizeX;
			SizeY = (*PPlatformData)->SizeY;
			SizeZ = (*PPlatformData)->GetNumSlices();
		}
	}

	OutSizeX = SizeX;
	OutSizeY = SizeY;
	OutSizeZ = SizeZ;
}

void UTexture::GetBuiltTextureSize(const ITargetPlatform* TargetPlatform, int32& OutSizeX, int32& OutSizeY, int32& OutSizeZ) const
{
	const ITargetPlatformSettings* TargetPlatformSettings = nullptr;
	const ITargetPlatformControls* TargetPlatformControls = nullptr;
	
	if ( TargetPlatform )
	{
		TargetPlatformSettings = TargetPlatform->GetTargetPlatformSettings();
		TargetPlatformControls = TargetPlatform->GetTargetPlatformControls();
	}

	GetBuiltTextureSize(TargetPlatformSettings,TargetPlatformControls, OutSizeX, OutSizeY, OutSizeZ);
}


FVector3f UTexture::Blueprint_GetBuiltTextureSize()
{
	const ITargetPlatformSettings* TargetPlatformSettings = nullptr;
	const ITargetPlatformControls* TargetPlatformControls = nullptr;

	#if WITH_EDITOR
	{
		const ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
		if ( TargetPlatform )
		{
			TargetPlatformSettings = TargetPlatform->GetTargetPlatformSettings();
			TargetPlatformControls = TargetPlatform->GetTargetPlatformControls();
		}
	}
	#endif

	// when called in non-Editor context, GetBuiltTextureSize will return the cooked data size in PlatformData

	int32 OutSizeX=0, OutSizeY=0, OutSizeZ=0;
	GetBuiltTextureSize(TargetPlatformSettings,TargetPlatformControls,OutSizeX,OutSizeY,OutSizeZ);

	return FVector3f(OutSizeX,OutSizeY,OutSizeZ);
}

// this should not be called directly; it is called from TargetPlatform GetTextureFormats
//	entry point API is GetPlatformTextureFormatNamesWithPrefix
FName GetDefaultTextureFormatName( const ITargetPlatformSettings* TargetPlatformSettings, const ITargetPlatformControls* TargetPlatformControls, const UTexture* Texture, int32 LayerIndex, 
	bool bSupportCompressedVolumeTexture, int32 Unused_BlockSize, bool bSupportFilteredFloat32Textures )
{
	FName TextureFormatName = NAME_None;

#if WITH_EDITOR
	// Supported texture format names.
	static FName NameDXT1("DXT1");
	static FName NameDXT5("DXT5");
	static FName NameDXT5n("DXT5n");
	static FName NameAutoDXT("AutoDXT");
	static FName NameBC4("BC4");
	static FName NameBC5("BC5");
	static FName NameBGRA8("BGRA8");
	static FName NameXGXR8("XGXR8");
	static FName NameG8("G8");
	static FName NameG16("G16");
	static FName NameVU8("VU8");
	static FName NameRGBA16F("RGBA16F");
	static FName NameRGBA32F("RGBA32F");
	static FName NameR16F("R16F");
	static FName NameR32F("R32F");
	static FName NameBC6H("BC6H");
	static FName NameBC7("BC7");
	static FName NameR5G6B5("R5G6B5");
	static FName NameA1RGB555("A1RGB555");
	

	check(TargetPlatformSettings);

	FTextureFormatSettings FormatSettings;
	Texture->GetLayerFormatSettings(LayerIndex, FormatSettings);

	const ETextureSourceFormat SourceFormat = Texture->GetPartial<FTextureBuildData>().Source.GetFormat(LayerIndex);

	// output format is primarily determined from the CompressionSettings (TC)

	// see if compression needs to be forced off even if requested :
	bool bNoCompression = FormatSettings.CompressionNone				// Code wants the texture uncompressed.
		|| (TargetPlatformControls->HasEditorOnlyData() && Texture->GetPartial<FTextureBuildData>().DeferCompression)	// The user wishes to defer compression, this is ok for the Editor only.
		|| (FormatSettings.CompressionSettings == TC_EditorIcon) // TC_EditorIcon is "UserInterface2D"
		|| (Texture->LODGroup == TEXTUREGROUP_ColorLookupTable)	// Textures in certain LOD groups should remain uncompressed.
		|| (Texture->LODGroup == TEXTUREGROUP_Bokeh)
		|| (Texture->LODGroup == TEXTUREGROUP_IESLightProfile)
		|| ((Texture->GetMaterialType() == MCT_VolumeTexture) && !bSupportCompressedVolumeTexture)
		|| FormatSettings.CompressionSettings == TC_EncodedReflectionCapture;

	if (!bNoCompression)
	{
		int32 SizeX,SizeY;
		Texture->GetBuiltTextureSize(TargetPlatformSettings,TargetPlatformControls,SizeX,SizeY);

	
		// Don't compress textures smaller than the DXT block size.
		// Also force uncompressed if size of top mip is not a multiple of 4
		// note that even if top mip is a multiple of 4, lower may not be
		// we can only choose compression if it's supported by all platforms/RHI's (else check TargetPlatform->SupportsFeature)
		// note: does not use the passed-in "BlockSize" parameter, hard coded to 4
		//	 that is correct because ASTC does not require block alignment, only DXTC does which is always a 4-size block
		if ( (SizeX < 4) || (SizeY < 4) || (SizeX % 4 != 0) || (SizeY % 4 != 0) )
		{
			bNoCompression = true;
		}
	}

	bool bUseDXT5NormalMap = false;

	FString UseDXT5NormalMapsString;

	if (TargetPlatformSettings->GetConfigSystem()->GetString(TEXT("SystemSettings"), TEXT("Compat.UseDXT5NormalMaps"), UseDXT5NormalMapsString, GEngineIni))
	{
		bUseDXT5NormalMap = FCString::ToBool(*UseDXT5NormalMapsString);
	}

	// Determine the pixel format of the (un/)compressed texture

	if (FormatSettings.CompressionSettings == TC_LQ)
	{
		bool bLQCompressionSupported = TargetPlatformControls->SupportsLQCompressionTextureFormat();
		if(bLQCompressionSupported)
		{
			TextureFormatName = FormatSettings.CompressionNoAlpha ? NameR5G6B5 : NameA1RGB555;
		}
		else
		{
			TextureFormatName = FormatSettings.CompressionNoAlpha ? NameDXT1 : NameDXT5;
		}
	}
	else if (FormatSettings.CompressionSettings == TC_HDR)
	{
		TextureFormatName = NameRGBA16F;
	}
	else if (FormatSettings.CompressionSettings == TC_HDR_F32)
	{
		TextureFormatName = NameRGBA32F;
	}
	else if (FormatSettings.CompressionSettings == TC_Normalmap)
	{
		TextureFormatName = bUseDXT5NormalMap ? NameDXT5n : NameBC5;
	}
	else if (FormatSettings.CompressionSettings == TC_VectorDisplacementmap)
	{
		TextureFormatName = NameBGRA8;
	}
	else if (FormatSettings.CompressionSettings == TC_Grayscale || 
		FormatSettings.CompressionSettings == TC_Displacementmap)
	{
		// TC_Displacementmap and TC_Grayscale are almost identical
		//	EXCEPT Grayscale sets bReplicateRed (R -> RGB) and DisplacementMap sets bReplicateAlpha (A -> RGBA)
		//	Grayscale reads source R, Displacementmap reads source A
		
		// Grayscale is G8 output, unless source is specifically G16
		//	(eg. RGBA16 source still uses G8 output, not G16)
		if (SourceFormat == TSF_G16)
		{
			TextureFormatName = NameG16;
		}
		else
		{
			TextureFormatName = NameG8;
		}

		/*
		// @todo Oodle: consider alternatively, use G16 for all 16-bit and floating point sources
		if (SourceFormat == TSF_G8 || SourceFormat == TSF_BGRA8)
		{
			TextureFormatName = NameG8;
		}
		else
		{
			// 16 bit or float sources
			TextureFormatName = NameG16;
		}
		*/
	}
	else if ( FormatSettings.CompressionSettings == TC_Alpha)
	{
		TextureFormatName = NameBC4;
	}
	else if (FormatSettings.CompressionSettings == TC_DistanceFieldFont)
	{
		TextureFormatName = NameG8;
	}
	else if ( FormatSettings.CompressionSettings == TC_HDR_Compressed )
	{
		TextureFormatName = NameBC6H;
	}
	else if ( FormatSettings.CompressionSettings == TC_BC7 )
	{
		TextureFormatName = NameBC7;
	}
	else if (FormatSettings.CompressionSettings == TC_HalfFloat)
	{
		TextureFormatName = NameR16F;
	}
	else if (FormatSettings.CompressionSettings == TC_SingleFloat)
	{
		TextureFormatName = NameR32F;
	}
	else if ( FormatSettings.CompressionSettings == TC_Default ||
			FormatSettings.CompressionSettings == TC_Masks )
	{
		if (FormatSettings.CompressionNoAlpha)
		{
			// CompressionNoAlpha changes AutoDXT to DXT1 early
			//	this is unnecessary/redundant, I believe
			//  the later handling of AutoDXT would make this same mapping
			TextureFormatName = NameDXT1;
		}
		else
		{
			// CompressionForceAlpha is applied later, where the bHasAlpha/DetectAlpha check is done and AutoDXT is resolved
			// alternatively it could be mapped immediately to NameDXT5 here.

			TextureFormatName = NameAutoDXT;
		}
	}
	else
	{
		// un-handled CompressionSettings cases will have TextureFormatName == none and go into the bNoCompression branch below
		// alternatively, should TC_EditorIcon be an explicit branch rather than relying on bNoCompression?
		check( TextureFormatName == NAME_None );
	}

	bool bTextureFormatNameIsCompressed =
		(TextureFormatName == NameDXT1) ||
		(TextureFormatName == NameAutoDXT) ||
		(TextureFormatName == NameDXT5) ||
		(TextureFormatName == NameDXT5n) ||
		(TextureFormatName == NameBC4) ||
		(TextureFormatName == NameBC5) ||
		(TextureFormatName == NameBC6H) ||
		(TextureFormatName == NameBC7);
	
	// if !bTextureFormatNameIsCompressed , we already picked an uncompressed format from TC, leave it alone
	if ( (bNoCompression && bTextureFormatNameIsCompressed) || TextureFormatName == NAME_None )
	{
		// TC_EditorIcon & TC_EncodedReflectionCapture weren't handled in the CompressionSettings branches above
		//	so will have FormatName == None and come in here
		
		if (FormatSettings.CompressionSettings == TC_Normalmap && bUseDXT5NormalMap)
		{
			// move R to A like we do for DXT5 normal maps : (NameDXT5n)
			TextureFormatName = NameXGXR8;
		}
		else if (FormatSettings.CompressionSettings == TC_HDR_Compressed )
		{
			TextureFormatName = NameRGBA16F;
		}
		else if (Texture->HasHDRSource(LayerIndex))
		{
			// note that if user actually selected an HDR TC we do not come in here
			// @todo Oodle : consider removing HasHDRSource ; user did not pick an HDR TC output format
			TextureFormatName = NameRGBA16F;
		}
		else if (SourceFormat == TSF_G16 &&
			(FormatSettings.CompressionSettings == TC_Grayscale || FormatSettings.CompressionSettings == TC_Displacementmap) )
		{
			// we can only output one channel formats if TC tells the shader to replicate R to RGB
			//	see ShouldUseGreyScaleEditorVisualization and GetSamplerTypeForTexture
			TextureFormatName = NameG16;
		}
		else if (SourceFormat == TSF_G8 &&
			(FormatSettings.CompressionSettings == TC_Grayscale || FormatSettings.CompressionSettings == TC_Displacementmap) )
		{
			// we can only output one channel formats if TC tells the shader to replicate R to RGB
			//	see ShouldUseGreyScaleEditorVisualization and GetSamplerTypeForTexture
			TextureFormatName = NameG8;
		}
		else
		{
			// note CompressionNoAlpha no longer kills alpha if it's forced to uncompressed (eg. because size is not multiple of 4)
			TextureFormatName = NameBGRA8;
		}
	}

	// fix up stage :

	// Some PC GPUs don't support sRGB read from G8 textures (e.g. AMD DX10 cards on ShaderModel3.0)
	// This solution requires 4x more memory but a lot of PC HW emulate the format anyway
	// note: GrayscaleSRGB is off on all targetplatforms currently
	// someday: I think this could use G16 instead and be half the size
	//	 (that's doing the gamma->linear in the G8->G16 conversion)
	if ((TextureFormatName == NameG8) && FormatSettings.SRGB && !TargetPlatformSettings->SupportsFeature(ETargetPlatformFeatures::GrayscaleSRGB))
	{
		TextureFormatName = NameBGRA8;
	}
	
	// remap 32F to 16F if not supported :
	if ( !bSupportFilteredFloat32Textures &&
		( TextureFormatName == NameR32F || TextureFormatName == NameRGBA32F ) )
	{
		// Texture::Filter can be manually set to TF_Nearest , if it's Default it comes from LOD Group
		//   eg. Nearest for TEXTUREGROUP_ColorLookupTable and TEXTUREGROUP_Pixels2D
		const UTextureLODSettings& LODSettings = TargetPlatformSettings->GetTextureLODSettings();
		ETextureSamplerFilter Filter = LODSettings.GetSamplerFilter(Texture);

		if ( Filter != ETextureSamplerFilter::Point )
		{
			// non-Point filters require remap

			UE_LOGF(LogTexture, Display, "32 bit float texture changed to 16F because Filter is not Nearest and !bSupportFilteredFloat32Textures : %ls", *Texture->GetPathName());

			if (TextureFormatName == NameR32F)
			{
				TextureFormatName = NameR16F;
			}
			else 
			{
				check(TextureFormatName == NameRGBA32F);

				TextureFormatName = NameRGBA16F;
			}			
		}
	}

	// if we are using a placeholder texture, just DXT it with no alpha.
	if (Texture->Availability == ETextureAvailability::CPU)
	{
		TextureFormatName = NameDXT1;
	}
#endif //WITH_EDITOR

	//FName Result = ConditionalGetPrefixedFormat(TextureFormatName, TargetPlatform, bOodleTextureSdkVersionIsNone);
	// changed : now NOT prefixed here, so that targetplatform remaps receive format without prefix
	//	will be done by GetPlatformTextureFormatNamesWithPrefix, after target platform remaps

	return TextureFormatName;
}
FName GetDefaultTextureFormatName(const ITargetPlatform* TargetPlatform, const UTexture* Texture, int32 LayerIndex,
	bool bSupportCompressedVolumeTexture, int32 Unused_BlockSize, bool bSupportFilteredFloat32Textures)
{
	return GetDefaultTextureFormatName(TargetPlatform->GetTargetPlatformSettings(), TargetPlatform->GetTargetPlatformControls(), Texture, LayerIndex, bSupportCompressedVolumeTexture, Unused_BlockSize, bSupportFilteredFloat32Textures);
}

void GetAllDefaultTextureFormats( const class ITargetPlatform* TargetPlatform, TArray<FName>& OutFormats)
{
}

void GetAllDefaultTextureFormats( const class ITargetPlatformSettings* TargetPlatformSettings, TArray<FName>& OutFormats)
{
}

#if WITH_EDITOR
// this is the entry point API to get the texture format name
void UTexture::GetPlatformTextureFormatNamesWithPrefix(const class ITargetPlatform* TargetPlatform,TArray< TArray<FName> >& OutFormats) const
{
	check( OutFormats.Num() == 0 );

	// does GetDefaultTextureFormatNamePerLayer then per-platform remaps , then (optionally) adds platform prefix
	//   (platform prefix implies tiling)
	TargetPlatform->GetTextureFormats(this,OutFormats);

	// almost always == 1, except for Android_Multi, which makes an array of layer formats per variant
	// also OutFormats.Num() == 0 for server-only platforms
	
	// note : FinalizeVirtualTextureLayerFormat can do another set of remaps later; consider moving that here

	// now do optional Oodle prefix after platform remaps :

	bool bOodleTextureSdkVersionIsNone = GetPartial<FTextureBuildData>().OodleTextureSdkVersion.IsNone();

	for( TArray<FName> & LayerFormats : OutFormats )
	{
		// conditional prefix only applies the prefix if the prefixed format is supported.
		//	eg. AutoDXT becomes OODLE_AutoDXT but ETC and RGBA8 do not change.
		// The Oodle prefixing & support test should always be last, and no more format remapping should be done after that point.

		for (int32 LayerIndex = 0; LayerIndex < LayerFormats.Num(); ++LayerIndex)
		{
			FName StartName = LayerFormats[LayerIndex];
	
			// can NOT just split name using underscore to get the Platform prefix and Format suffix
			//	because format names have underscores in them (ASTC_ and ETC2_)

			FName WithoutPlatformPrefixName = UE::TextureBuildUtilities::TextureFormatRemovePlatformPrefixFromName(StartName);
			FString WithoutPlatformPrefix = WithoutPlatformPrefixName.ToString();
			checkSlow( StartName.ToString().Find( WithoutPlatformPrefix ) != INDEX_NONE );

			FName ModifiedName = ConditionalGetPrefixedFormat(WithoutPlatformPrefixName, TargetPlatform, bOodleTextureSdkVersionIsNone);
			if ( WithoutPlatformPrefixName != ModifiedName )
			{
				// Got Oodle prefix, now put platform prefix back on :
			
				FString StartNameString = StartName.ToString();
				if ( WithoutPlatformPrefix.Len() < StartNameString.Len() )
				{
					FString PlatformPrefix = StartNameString.Left( StartNameString.Len() - WithoutPlatformPrefix.Len() );
					check( PlatformPrefix + WithoutPlatformPrefix == StartName );

					LayerFormats[LayerIndex] = FName( PlatformPrefix + ModifiedName.ToString() );
					// should now be like PLATFORM_PREFIX_FORMAT
				}
				else
				{
					LayerFormats[LayerIndex] = ModifiedName;
					// should now be like PREFIX_FORMAT
				}
			}
		}
	}

	// result should be :
	//	PLATFORM_PREFIX_FORMAT
	//  (platform and prefix both optional)
}
#endif

void GetDefaultTextureFormatNamePerLayer(TArray<FName>& OutFormatNames, const class ITargetPlatformSettings* TargetPlatformSettings, const class ITargetPlatformControls* TargetPlatformControls, const class UTexture* Texture,
	bool bSupportCompressedVolumeTexture, int32 Unused_BlockSize, bool bSupportFilteredFloat32Textures )
{
#if WITH_EDITOR
	OutFormatNames.Reserve(Texture->GetPartial<FTextureBuildData>().Source.GetNumLayers());
	for (int32 LayerIndex = 0; LayerIndex < Texture->GetPartial<FTextureBuildData>().Source.GetNumLayers(); ++LayerIndex)
	{
		OutFormatNames.Add(GetDefaultTextureFormatName(TargetPlatformSettings, TargetPlatformControls, Texture, LayerIndex, bSupportCompressedVolumeTexture, Unused_BlockSize, bSupportFilteredFloat32Textures));
	}
#endif // WITH_EDITOR
}
void GetDefaultTextureFormatNamePerLayer(TArray<FName>& OutFormatNames, const class ITargetPlatform* TargetPlatform, const class UTexture* Texture,
	bool bSupportCompressedVolumeTexture, int32 Unused_BlockSize, bool bSupportFilteredFloat32Textures)
{
	GetDefaultTextureFormatNamePerLayer(OutFormatNames, TargetPlatform->GetTargetPlatformSettings(), TargetPlatform->GetTargetPlatformControls(), Texture, bSupportCompressedVolumeTexture, Unused_BlockSize, bSupportFilteredFloat32Textures);
}

#if WITH_EDITOR

void UTexture::NotifyMaterials(const ENotifyMaterialsEffectOnShaders EffectOnShaders)
{
	// Create a material update context to safely update materials.
	{
		FMaterialUpdateContext UpdateContext;
		FObjectCacheContextScope ObjectCache;

		// Notify any material that uses this texture
		TSet<UMaterial*> BaseMaterialsThatUseThisTexture;
		for (UMaterialInterface* MaterialInterface : ObjectCache.GetContext().GetMaterialsAffectedByTexture(this))
		{
			UpdateContext.AddMaterialInterface(MaterialInterface);
			// This is a bit tricky. We want to make sure all materials using this texture are
			// updated. Materials are always updated. Material instances may also have to be
			// updated and if they have static permutations their children must be updated
			// whether they use the texture or not! The safe thing to do is to add the instance's
			// base material to the update context causing all materials in the tree to update.
			BaseMaterialsThatUseThisTexture.Add(MaterialInterface->GetMaterial());
		}

		// Go ahead and update any base materials that need to be.
		if (EffectOnShaders == ENotifyMaterialsEffectOnShaders::Default)
		{
			for (TSet<UMaterial*>::TConstIterator It(BaseMaterialsThatUseThisTexture); It; ++It)
			{
				(*It)->PostEditChange();
			}
		}
		else
		{
			FPropertyChangedEvent EmptyPropertyUpdateStruct(nullptr);
			for (TSet<UMaterial*>::TConstIterator It(BaseMaterialsThatUseThisTexture); It; ++It)
			{
				(*It)->PostEditChangePropertyInternal(EmptyPropertyUpdateStruct, UMaterial::EPostEditChangeEffectOnShaders::DoesNotInvalidate);
			}
		}
	}
}

#endif //WITH_EDITOR

int64 UTexture::Blueprint_GetMemorySize() const
{
	return CalcTextureMemorySizeEnum(TMC_ResidentMips);
}

void UTexture::Blueprint_GetTextureSourceDiskAndMemorySize(int64 & OutDiskSize,int64 & OutMemorySize) const
{
#if WITH_EDITORONLY_DATA
	OutMemorySize = GetPartial<FTextureBuildData>().Source.CalcMipSize(0);
	OutDiskSize = GetPartial<FTextureBuildData>().Source.GetSizeOnDisk();
#else
	OutDiskSize = OutMemorySize = 0;
	UE_LOGF(LogTexture, Error, "Blueprint_GetTextureSourceDiskAndMemorySize can only be called WITH_EDITORONLY_DATA. (%ls)", *GetName());
#endif
}

bool UTexture::Blueprint_GetTextureSourceIdString(FString& OutTextureSourceId)
{
	OutTextureSourceId.Reset();

#if WITH_EDITORONLY_DATA
	if (!GetPartial<FTextureBuildData>().Source.IsValid())
	{
		return false;
	}
	OutTextureSourceId = GetPartial<FTextureBuildData>().Source.GetIdString();
	return true;
#else
	return false;
#endif
}

bool UTexture::ComputeTextureSourceChannelMinMax(FLinearColor & OutColorMin, FLinearColor & OutColorMax) const
{
	// make sure we fill the outputs if we return failure :
	OutColorMin = FLinearColor(ForceInit);
	OutColorMax = FLinearColor(ForceInit);

#if WITH_EDITORONLY_DATA
	if (GetPartial<FTextureBuildData>().Source.HasLayerColorInfo())
	{
		TArray<FTextureSourceLayerColorInfo> LayerColorInfo;
		GetPartial<FTextureBuildData>().Source.GetLayerColorInfo(LayerColorInfo);

		// This function only operates on layer 1. 
		OutColorMin = LayerColorInfo[0].ColorMin;
		OutColorMax = LayerColorInfo[0].ColorMax;
		return true;
	}
	else if (GetPartial<FTextureBuildData>().Source.ComputeChannelLinearMinMax(0 /* layer index */, OutColorMin, OutColorMax))
	{
		return true;
	}

	UE_LOGF(LogTexture, Error, "ComputeTextureSourceChannelMinMax failed to GetMipImage. (%ls)", *GetName());
	return false;
#else
	UE_LOGF(LogTexture, Error, "ComputeTextureSourceChannelMinMax can only be called WITH_EDITORONLY_DATA. (%ls)", *GetName());
	return false;
#endif
}


// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterDCCExport.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacterPaletteEditorModule.h"
#include "MetaHumanCharacterBodyTextureUtils.h"
#include "MetaHumanCharacterThumbnailRenderer.h"
#include "Subsystem/MetaHumanCharacterBuild.h"

#include "TG_Material.h"
#include "TG_Graph.h"
#include "Blueprint/TG_AsyncExportTask.h"
#include "Editor/EditorEngine.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "Logging/StructuredLog.h"
#include "Framework/Application/SlateApplication.h"
#include "DesktopPlatformModule.h"
#include "Developer/FileUtilities/Public/FileUtilities/ZipArchiveWriter.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/ScopeExit.h"
#include "Editor/EditorEngine.h"
#include "DNAUtils.h"
#include "Misc/EngineVersion.h"
#include "ObjectTools.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "MetaHumanCharacterPaletteProjectSettings.h"
#include "JsonObjectConverter.h"
#include "Logging/MessageLog.h"
#include "Misc/UObjectToken.h"
#include "Misc/AssertionMacros.h"
#include "IMessageLogListing.h"
#include "MessageLogModule.h"

extern UNREALED_API UEditorEngine* GEditor;

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"


namespace UE::MetaHuman
{
	static bool ExportCommonSourceAssets(const FString& DCCSourceAssetsPath, FZipArchiveWriter& InArchiveWriter)
	{
		bool bResult = true;
	
		auto AddFolderFilesToArchive = [DCCSourceAssetsPath, &InArchiveWriter, &bResult](const FString& SubFolder)
			{
				// Adding common source files.
				const FString MapsFolder = DCCSourceAssetsPath / SubFolder;
				const FString SourceMapsFolder = FPaths::ConvertRelativePathToFull(MapsFolder);

				TArray<FString> FoundFiles;
				IFileManager::Get().FindFiles(FoundFiles, *SourceMapsFolder);
				for (FString& SourceAssetFile : FoundFiles)
				{
					const FString FullAssetPath = FPaths::ConvertRelativePathToFull(SourceMapsFolder / SourceAssetFile);
					TArray<uint8> Data;
					if (FFileHelper::LoadFileToArray(Data, *FullAssetPath))
					{
						InArchiveWriter.AddFile(TEXT("SourceAssets") / SubFolder / SourceAssetFile, Data, FDateTime::Now());
					}
					else
					{
						const FText Message = FText::Format(
							LOCTEXT("DCCExportFailure_CopyCommonAsset", "Failed to copy {0}."),
							FText::FromString(FullAssetPath));

						FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);
						bResult = false;
					}
				}
			};

		AddFolderFilesToArchive(TEXT("maps"));
		AddFolderFilesToArchive(TEXT("masks"));
		AddFolderFilesToArchive(TEXT("shaders"));

		return bResult;
	}

	static bool WriteImageToArchiveAsPng(FImageView InImage, const FString& InImageName, FZipArchiveWriter& InArchiveWriter)
	{
		TArray64<uint8> Data;
		if (FImageUtils::CompressImage(Data, TEXT("png"), InImage))
		{
			InArchiveWriter.AddFile(InImageName + TEXT(".png"), Data, FDateTime::Now());
			return true;
		}

		const FText Message = FText::Format(LOCTEXT("DCCExportFailure_CompressTimage", "Failed to compress image {0}."), FText::FromString(InImageName));
		FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);
		return false;
	}

	static void AddBaseImageToDeltaImage(FImageView InBaseImage, FImageView InOutDeltaImage, float InScaleFactor) 
	{
		check(InBaseImage.SizeX == InOutDeltaImage.SizeX && InBaseImage.SizeY == InOutDeltaImage.SizeY && 
			InBaseImage.NumSlices == InOutDeltaImage.NumSlices && InBaseImage.Format == InOutDeltaImage.Format 
			&& InBaseImage.Format == ERawImageFormat::BGRA8);

		TArrayView64<FColor> BaseImageData = InBaseImage.AsBGRA8();
		TArrayView64<FColor> DeltaImageData = InOutDeltaImage.AsBGRA8();
		check(BaseImageData.Num() == DeltaImageData.Num());

		for (int32 Pixel = 0; Pixel < BaseImageData.Num(); ++Pixel)
		{
			// we need to clamp to ensure there are no artifacts in the output images
			DeltaImageData[Pixel].R = uint8(FMath::Clamp(FMath::RoundToInt((float(DeltaImageData[Pixel].R) - 127.0f) * InScaleFactor + float(BaseImageData[Pixel].R)), 0, 255));
			DeltaImageData[Pixel].G = uint8(FMath::Clamp(FMath::RoundToInt((float(DeltaImageData[Pixel].G) - 127.0f) * InScaleFactor + float(BaseImageData[Pixel].G)), 0, 255));
			DeltaImageData[Pixel].B = uint8(FMath::Clamp(FMath::RoundToInt((float(DeltaImageData[Pixel].B) - 127.0f) * InScaleFactor + float(BaseImageData[Pixel].B)), 0, 255));
		}
	}


	static bool WriteToArchive(const FString& Filename, const FString& RootPackagePath, FZipArchiveWriter& ArchiveWriter)
	{
		TArray<uint8> Data;
		if (!FFileHelper::LoadFileToArray(Data, *Filename))
		{
			const FText Message = FText::Format(LOCTEXT("DCCExportFailure_LoadFile", "Failed to load file {0}."), FText::FromString(Filename));
			FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);
			return false;
		}
		
		FString RelativeFilename = Filename;
		FPaths::MakePathRelativeTo(RelativeFilename, *RootPackagePath);
		ArchiveWriter.AddFile(RelativeFilename, Data, FDateTime::Now());
		return true;
	}

	static bool ExportDNAFiles(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, FZipArchiveWriter& ArchiveWriter)
	{
		bool bResult = true;

		if (InMetaHumanCharacter->HasFaceDNA())
		{
			TArray<uint8> FaceDNABuffer = InMetaHumanCharacter->GetFaceDNABuffer();
			ArchiveWriter.AddFile(TEXT("head.dna"), FaceDNABuffer, FDateTime::Now());
		}
		else
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("DCCExportFailure_NoFaceDNA", "Character asset has no face DNA."))
				->AddToken(FUObjectToken::Create(InMetaHumanCharacter));
			bResult = false;
		}

		TNotNull<UMetaHumanCharacterEditorSubsystem*> MetaHumanCharacterSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

		// TODO: not use actor body skel mesh?
		if (const USkeletalMesh* ConstBodySkeletalMesh = MetaHumanCharacterSubsystem->Debug_GetBodyEditMesh(InMetaHumanCharacter))
		{
			// Cast away const-ness for GetAssetUserData. The mesh will not be modified.
			USkeletalMesh* BodySkeletalMesh = const_cast<USkeletalMesh*>(ConstBodySkeletalMesh);
			if (UDNAAsset* BodyDNA = BodySkeletalMesh->GetAssetUserData<UDNAAsset>())
			{
				TSharedRef<IDNAReader> BodyDnaReader = MetaHumanCharacterSubsystem->GetBodyState(InMetaHumanCharacter)->StateToDna(BodyDNA);
				TArray<uint8> BodyDnaBuffer = ReadStreamFromDNA(&BodyDnaReader.Get(), EDNADataLayer::All);
				ArchiveWriter.AddFile(TEXT("body.dna"), BodyDnaBuffer, FDateTime::Now());
			}
			else
			{
				FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("DCCExportFailure_NoBodyDNA", "Character asset has no body DNA."))
					->AddToken(FUObjectToken::Create(InMetaHumanCharacter)); bResult = false;
			}
		}
		else
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("DCCExportFailure_NoBodySkeletalMesh", "Character asset has no body Skeletal Mesh."))
				->AddToken(FUObjectToken::Create(InMetaHumanCharacter)); 
			bResult = false;
		}

		return bResult;
	}


	static bool GetSynthesizedFaceTextureDataCopy(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, EFaceTextureType InTextureType, FImageView& OutFaceImage, TArray<uint8>& OutDataCopy)
	{
		bool bResult = true;

		const FMetaHumanCharacterTextureInfo* TextureInfo = InMetaHumanCharacter->SynthesizedFaceTexturesInfo.Find(InTextureType);

		if (!TextureInfo)
		{
			bResult = false;
		}
		else
		{
			TFuture<FSharedBuffer> SynthesizedImageBuffer = InMetaHumanCharacter->GetSynthesizedFaceTextureDataAsync(InTextureType);
			if (!SynthesizedImageBuffer.Get().IsNull())
			{
				FImageInfo ImageInfo = TextureInfo->ToImageInfo();
				int32 TotalSize = ImageInfo.GetBytesPerPixel() * ImageInfo.GetNumPixels();
				OutDataCopy.SetNumUninitialized(TotalSize);

				if (SynthesizedImageBuffer.Get().GetData() != nullptr)
				{
					FMemory::Memcpy(OutDataCopy.GetData(), SynthesizedImageBuffer.Get().GetData(), TotalSize);
				}

				OutFaceImage = FImageView(ImageInfo, reinterpret_cast<void*>(OutDataCopy.GetData()));
			}
			else
			{
				const FText Message = FText::Format(LOCTEXT("DCCExportFailure_NoFaceTexture", "Failed to load face texture {0}."),
					FText::FromString(StaticEnum<EFaceTextureType>()->GetAuthoredNameStringByValue(static_cast<int64>(InTextureType))));
				FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);
				bResult = false;
			}
		}

		return bResult;
	}

	static bool ExportSourceTextures(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, FString MapsFolder, FZipArchiveWriter& ArchiveWriter)
	{
		bool bResult = true;

		// animated maps are stored as deltas, so we need to add these to the base texture 
		// we need to take a copy
		TArray<uint8> BaseColorDataCopy;
		FImageView BaseColor;
		bResult &= GetSynthesizedFaceTextureDataCopy(InMetaHumanCharacter, EFaceTextureType::Basecolor, BaseColor, BaseColorDataCopy);
		TArray<uint8> NormalDataCopy;
		FImageView Normal;
		bResult &= GetSynthesizedFaceTextureDataCopy(InMetaHumanCharacter, EFaceTextureType::Normal, Normal, NormalDataCopy);

		if (bResult)
		{
			for (const TPair<EFaceTextureType, FMetaHumanCharacterTextureInfo>& Pair : InMetaHumanCharacter->SynthesizedFaceTexturesInfo)
			{
				const EFaceTextureType TextureType = Pair.Key;

				FImageView CurImage;
				TFuture<FSharedBuffer> SynthesizedImageBuffer; // make sure this doesn't go out of scope

				if (TextureType == EFaceTextureType::Basecolor)
				{
					CurImage = BaseColor;
				}
				else if (TextureType == EFaceTextureType::Normal)
				{
					CurImage = Normal;
				}
				else
				{
					const FMetaHumanCharacterTextureInfo* TextureInfo = InMetaHumanCharacter->SynthesizedFaceTexturesInfo.Find(TextureType);

					if (!TextureInfo)
					{
						bResult = false;
					}
					else
					{
						SynthesizedImageBuffer = InMetaHumanCharacter->GetSynthesizedFaceTextureDataAsync(TextureType);
						if (!SynthesizedImageBuffer.Get().IsNull())
						{
							CurImage = FImageView(TextureInfo->ToImageInfo(), const_cast<void*>(SynthesizedImageBuffer.Get().GetData()));
						}
						else
						{
							const FText Message = FText::Format(LOCTEXT("DCCExportFailure_NoFaceTexture", "Failed to load face texture {0}."),
								FText::FromString(StaticEnum<EFaceTextureType>()->GetAuthoredNameStringByValue(static_cast<int64>(TextureType))));
							FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);
							bResult = false;
						}
					}
				}

				if (bResult && TextureType == EFaceTextureType::Basecolor_Animated_CM1 || TextureType == EFaceTextureType::Basecolor_Animated_CM2 ||
					TextureType == EFaceTextureType::Basecolor_Animated_CM3)
				{		
					AddBaseImageToDeltaImage(BaseColor, CurImage, /*InScaleFactor*/ 0.5f);
				}
				else if (bResult && TextureType == EFaceTextureType::Normal_Animated_WM1 || TextureType == EFaceTextureType::Normal_Animated_WM2 ||
					TextureType == EFaceTextureType::Normal_Animated_WM3)
				{
					AddBaseImageToDeltaImage(Normal, CurImage, /*InScaleFactor*/ 2.0f);
				}

				if (bResult)
				{
					// Add the type of the texture as a suffix to the filename
					const FString TextureTypeName = StaticEnum<EFaceTextureType>()->GetAuthoredNameStringByValue(static_cast<int64>(TextureType));
					const FString OutFileName = MapsFolder / TEXT("Head_") + TextureTypeName;

					bResult &= UE::MetaHuman::WriteImageToArchiveAsPng(CurImage, OutFileName, ArchiveWriter);
				}
			}
		}

		// Body textures
		{
			for (const TPair<EBodyTextureType, FMetaHumanCharacterTextureInfo>& Pair : InMetaHumanCharacter->HighResBodyTexturesInfo)
			{
				const EBodyTextureType TextureType = Pair.Key;
				const FMetaHumanCharacterTextureInfo& TextureInfo = Pair.Value;

				if (TextureType == EBodyTextureType::Body_Basecolor)
				{
					// Body color needs to be baked and is handled separately
					continue;
				}

				FImageView BodyTextureImage;
				TFuture<FSharedBuffer> BodyImageBuffer = InMetaHumanCharacter->GetHighResBodyTextureDataAsync(TextureType);
				if (!BodyImageBuffer.Get().IsNull())
				{
					BodyTextureImage = FImageView(TextureInfo.ToImageInfo(), const_cast<void*>(BodyImageBuffer.Get().GetData()));
				}
				else
				{
					const FText Message = FText::Format(LOCTEXT("DCCExportFailure_NoBodyTexture", "Failed to load body texture {0}."),
						FText::FromString(StaticEnum<EBodyTextureType>()->GetAuthoredNameStringByValue(static_cast<int64>(TextureType))));
					FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);
					bResult = false;
				}

				if (bResult)
				{
					const FString TextureTypeName = StaticEnum<EBodyTextureType>()->GetAuthoredNameStringByValue(static_cast<int64>(TextureType));
					const FString OutFileName = MapsFolder / TextureTypeName;
					bResult &= UE::MetaHuman::WriteImageToArchiveAsPng(BodyTextureImage, OutFileName, ArchiveWriter);
				}
			}
		}

		return bResult;
	}

	static bool ExportUnmodifiedTextures(FZipArchiveWriter& ArchiveWriter, FString MapsFolder, FString DCCRootPath)
	{
		auto AddSourceTextureToArchive = [&ArchiveWriter](const FString& TextureTypeName, UTexture2D* Texture) -> bool
			{
				FImage TextureImage;
				if (Texture && FImageUtils::GetTexture2DSourceImage(Texture, TextureImage))
				{
					return UE::MetaHuman::WriteImageToArchiveAsPng(TextureImage, TextureTypeName, ArchiveWriter);
				}

				const FText Message = FText::Format(LOCTEXT("DCCExportFailure_LoadTextureSource", "Failed to load source data for texture {0}."), FText::FromString(TextureTypeName));
				FMessageLog(UE::MetaHuman::MessageLogName).Error(Message); 
				return false;
			};


		// Teeth
		const FString TeethColorTexturePath = TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Lookdev_UHM/Teeth/Textures/T_Teeth_BaseColor.T_Teeth_BaseColor'");
		const FString TeethNormalTexturePath = TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Lookdev_UHM/Teeth/Textures/T_Teeth_Normal.T_Teeth_Normal'");
		bool bResult = AddSourceTextureToArchive(MapsFolder / TEXT("Teeth_Color"), LoadObject<UTexture2D>(nullptr, *TeethColorTexturePath));
		bResult &= AddSourceTextureToArchive(MapsFolder / TEXT("Teeth_Normal"), LoadObject<UTexture2D>(nullptr, *TeethNormalTexturePath));

		// Eyes, TODO: use texture graph to get the actively selected eye textures instead of the default textures
		const FString EyesColorTexturePath = DCCRootPath / TEXT("Defaults/Maps/Eyes_Color.png");
		const FString EyesNormalTexturePath = DCCRootPath / TEXT("Defaults/Maps/Eyes_Normal.png");
		bResult &= UE::MetaHuman::WriteToArchive(EyesColorTexturePath, DCCRootPath / TEXT("Defaults/"), ArchiveWriter);
		bResult &= UE::MetaHuman::WriteToArchive(EyesNormalTexturePath, DCCRootPath / TEXT("Defaults/"), ArchiveWriter);

		// Eyelashes, TODO: the active eyelashes texture does not seem to be correct
		//AddSourceTextureToArchive(TEXT("eyelashes_color"), FMetaHumanCharacterSkinMaterials::GetEyelashesMask(InMetaHumanCharacter->HeadModelSettings.Eyelashes));
		bResult &= UE::MetaHuman::WriteToArchive(DCCRootPath / TEXT("Defaults/Maps/Eyelashes_Color.png"), DCCRootPath / TEXT("Defaults/"), ArchiveWriter);

		return bResult;
	}

	static bool AddManifestToArchive(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, FZipArchiveWriter& ArchiveWriter)
	{
		const FString MetaHumanAssetName = InMetaHumanCharacter->GetName();
		
		// Write the manifest file
		FMetaHumanExportDCCManifest ExportManifest;
		ExportManifest.MetaHumanName = MetaHumanAssetName;
		ExportManifest.ExportPluginVersion = IPluginManager::Get().FindPlugin(UE_PLUGIN_NAME)->GetDescriptor().VersionName;
		ExportManifest.ExportEngineVersion = FEngineVersion::Current().ToString();
		ExportManifest.ExportedAt = FDateTime::Now();

		FString JsonString;
		if (!FJsonObjectConverter::UStructToJsonObjectString(ExportManifest, JsonString))
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("DCCExportFailure_ManifestParse", "Failed to parse manifest to json."));
			return false;
		}

		auto Convert = StringCast<ANSICHAR>(*JsonString);
		TConstArrayView<uint8, int32> JsonView(reinterpret_cast<const uint8*>(Convert.Get()), Convert.Length());
		ArchiveWriter.AddFile("ExportManifest.json", JsonView, FDateTime::Now());

		return true;
	}

	// Add a face thumbnail
	static bool AddThumbnailToArchive(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, FZipArchiveWriter& ArchiveWriter)
	{
		const FString MetaHumanAssetName = InMetaHumanCharacter->GetName();
		const UMetaHumanCharacter* CharacterConstPtr = InMetaHumanCharacter;

		// Render a thumbnail for the face with higher resolution than the default one
		UMetaHumanCharacterThumbnailRenderer* ThumbnailRenderer = nullptr;
		if (FThumbnailRenderingInfo* RenderInfo = UThumbnailManager::Get().GetRenderingInfo(const_cast<UMetaHumanCharacter*>(CharacterConstPtr)))
		{
			ThumbnailRenderer = Cast<UMetaHumanCharacterThumbnailRenderer>(RenderInfo->Renderer);
		}

		if (ThumbnailRenderer)
		{
			const uint32 Resolution = 1024;

			// Set the renderer camera position to 
			EMetaHumanCharacterThumbnailCameraPosition CurrentCameraPosition = ThumbnailRenderer->CameraPosition;
			ThumbnailRenderer->CameraPosition = EMetaHumanCharacterThumbnailCameraPosition::Face;

			FObjectThumbnail CharacterThumbnail;
			ThumbnailTools::RenderThumbnail(
				const_cast<UMetaHumanCharacter*>(CharacterConstPtr),
				Resolution, Resolution,
				ThumbnailTools::EThumbnailTextureFlushMode::AlwaysFlush,
				nullptr,
				&CharacterThumbnail);

			// Thumbnail rendering enqueues a rendering command, wait until it's complete
			FlushRenderingCommands();

			FImageView ThumbnailImage = CharacterThumbnail.GetImage();
			UE::MetaHuman::WriteImageToArchiveAsPng(ThumbnailImage, MetaHumanAssetName, ArchiveWriter);

			// Restore the camera position
			ThumbnailRenderer->CameraPosition = CurrentCameraPosition;

			return true;
		}

		FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("DCCExportFailure_GenerateThumbnail", "Failed to generate thumbnail"));
		return false;
	}

	static bool ExportChracterForDCC(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter, const FMetaHumanCharacterEditorDCCExportParameters& InExportParams)
	{
		const FString AbsPluginContentDir = FPaths::ConvertRelativePathToFull(IPluginManager::Get().FindPlugin(UE_PLUGIN_NAME)->GetContentDir());
		const FString DCCRootPath = AbsPluginContentDir / TEXT("Optional/DCC");
		const FString MapsFolder = TEXT("Maps");
		const FString CharacterName = InMetaHumanCharacter->GetName();
		const FString CharacterPath = InMetaHumanCharacter->GetPathName();

		// Project path for temporary assets used during he DCC export
		const FString TempAssetFolderPath = FPackageName::GetLongPackagePath(CharacterPath) / CharacterName / TEXT("DCCExportAssets");

		// Check if the archive file path is set and valid
		const FString ArchivePath = InExportParams.OutputFilePath;
		if (FPaths::FileExists(ArchivePath))
		{
			const FText Message = FText::Format(LOCTEXT("DCCExportFailure_ArchiveFileExists", "File {0} exists."), FText::FromString(ArchivePath));
			FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);
			return false;
		}

		IFileHandle* ArchiveFile = FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*ArchivePath);
		if (!ArchiveFile)
		{
			const FText Message = FText::Format(LOCTEXT("DCCExportFailure_CannotOpenArchive", "Failed creating archive {0}."), FText::FromString(ArchivePath));
			FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);
			return false;
		}

		// The zip writer closes the file handle
		FZipArchiveWriter ArchiveWriter(ArchiveFile);

		FScopedSlowTask ExportDCCTask(6, LOCTEXT("DCCExport_ExportCharacterTaskMessage", "Exporting MetaHuman Character asset for DCC"));
		ExportDCCTask.MakeDialog();

		// Face and body DNA
		if (!UE::MetaHuman::ExportDNAFiles(InMetaHumanCharacter, ArchiveWriter))
		{
			return false;
		}
		ExportDCCTask.EnterProgressFrame();

		// Face and body textures
		if (!UE::MetaHuman::ExportSourceTextures(InMetaHumanCharacter, MapsFolder, ArchiveWriter))
		{
			return false;
		}
		ExportDCCTask.EnterProgressFrame();

		// Body color texture needs to be baked
		{
			FImage BodyColorImage;
			if (!FMetaHumanCharacterEditorDCCExport::BakeBodyColorToImage(InMetaHumanCharacter, TempAssetFolderPath, CharacterName, BodyColorImage))
			{
				return false;
			}

			const FString TextureTypeName = StaticEnum<EBodyTextureType>()->GetAuthoredNameStringByValue(static_cast<int64>(EBodyTextureType::Body_Basecolor));
			const FString OutFileName = MapsFolder / TextureTypeName;
			if (!UE::MetaHuman::WriteImageToArchiveAsPng(BodyColorImage, OutFileName, ArchiveWriter))
			{
				return false;
			}
		}
		ExportDCCTask.EnterProgressFrame();

		if (!UE::MetaHuman::ExportUnmodifiedTextures(ArchiveWriter, MapsFolder, DCCRootPath))
		{
			return false;
		}
		ExportDCCTask.EnterProgressFrame();

		// Copy comon assets for all DCC exports
		if (!UE::MetaHuman::ExportCommonSourceAssets(DCCRootPath / TEXT("SourceAssets"), ArchiveWriter))
		{
			return false;
		}
		ExportDCCTask.EnterProgressFrame();

		// Add character info
		if (!UE::MetaHuman::AddManifestToArchive(InMetaHumanCharacter, ArchiveWriter))
		{
			return false;
		}

		// Add thumbnail
		if (!UE::MetaHuman::AddThumbnailToArchive(InMetaHumanCharacter, ArchiveWriter))
		{
			return false;
		}

		return true;
	}
} // namespace UE::MetaHuman


void FMetaHumanCharacterEditorDCCExport::ExportChracterForDCC(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter, const FMetaHumanCharacterEditorDCCExportParameters& InExportParams)
{
	FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
	MessageLogModule.GetLogListing(UE::MetaHuman::MessageLogName)->ClearMessages();

	const bool bWasSuccessful = UE::MetaHuman::ExportChracterForDCC(InMetaHumanCharacter, InExportParams);
	const FText SuccessMessageText = LOCTEXT("CharacterDCCExportSucceeded", "MetaHuman Character DCC export succeeded");
	const FText FailureMessageText = LOCTEXT("CharacterDCCExportFailed", "MetaHuman Character DCC export failed");

	FMetaHumanCharacterEditorBuild::ReportMessageLogErrors(bWasSuccessful, SuccessMessageText, FailureMessageText);
}

bool FMetaHumanCharacterEditorDCCExport::BakeBodyColorToImage(
	TNotNull<const UMetaHumanCharacter*> Character,
	const FString& TempAssetFolderPath,
	const FString& CharacterName,
	FImage& BodyColorImage)
{
	// Load TG instance from TG_DCC
	UTextureGraphInstance* BodyTextureGraph = LoadObject<UTextureGraphInstance>(nullptr, TEXT("/Script/Engine.TextureGraphInstance'/" UE_PLUGIN_NAME "/TextureGraphs/TGI_Body.TGI_Body'"));
	if (!BodyTextureGraph)
	{
		FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("DCCExportFailure_NoBodyTextureGraph", "No Texture Graph for baking the body is assigned to the pipeline"));
		return false;
	}
	UTextureGraphInstance* TextureGraphInstance = DuplicateObject<UTextureGraphInstance>(BodyTextureGraph, nullptr);

	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	UMaterialInstanceConstant* BodyPreviewMaterialInstance = MetaHumanCharacterEditorSubsystem->TryGetBodyMaterialInstance(Character);
	if (!BodyPreviewMaterialInstance)
	{
		FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("DCCExportFailure_NoBodyMaterial", "Failed to retrieve body material"));
		return false;
	}

	// set the body material instance as input to the TG
	FVarArgument* Argument = TextureGraphInstance->InputParams.VarArguments.Find(TEXT("Material"));
	if (!BodyPreviewMaterialInstance)
	{
		FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("DCCExportFailure_InvalidTGInput", "No Material input property for the body Texture Graph"));
		return false;
	}
	FTG_Material MaterialValue;
	MaterialValue.AssetPath = BodyPreviewMaterialInstance->GetPathName();
	Argument->Var.SetAs(MaterialValue);

	// find the output of the TG
	const FName OutBaseColorName = TEXT("Out_BaseColor");
	FTG_OutputSettings* OutputSettings = nullptr;
	for (TPair<FTG_Id, FTG_OutputSettings>& Pair : TextureGraphInstance->OutputSettingsMap)
	{
		// The Texture Graph team has provided us with this temporary workaround to get the 
		// output parameter name.
		//
		// The hardcoded constant will be removed when a proper solution is available.
		const int32 PinIndex = 3;
		const FTG_Id PinId(Pair.Key.NodeIdx(), PinIndex);

		if (TextureGraphInstance->Graph()->GetParamName(PinId) == OutBaseColorName)
		{
			OutputSettings = &Pair.Value;
			break;
		}
	}
	if (!OutputSettings)
	{
		const FText Message = FText::Format(
			LOCTEXT("DCCExportFailure_NoValidTGOutput", "No output in body Texture Graph named {0}."),
			FText::FromName(OutBaseColorName));

		FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);
		return false;
	}

	// Set temp output folder 
	OutputSettings->FolderPath = *TempAssetFolderPath;
	OutputSettings->BaseName = *(CharacterName + TEXT("_BakedBodySkin"));
	// Get a path to the generated texture
	const FString PackageName = OutputSettings->FolderPath.ToString() / OutputSettings->BaseName.ToString();
	const FString AssetPath = FString::Format(TEXT("{0}.{1}"), { PackageName, OutputSettings->BaseName.ToString() });
	TSoftObjectPtr<UTexture> GeneratedTexture = TSoftObjectPtr<UTexture>(FSoftObjectPath(AssetPath));

	// export the TG textures
	const bool bOverwriteTextures = true;
	const bool bSave = false;
	const bool bExportAll = false;
	UTG_AsyncExportTask* Task = UTG_AsyncExportTask::TG_AsyncExportTask(TextureGraphInstance, bOverwriteTextures, bSave, bExportAll);
	Task->ActivateBlocking(nullptr);

	if (UTexture2D* ActualTexture = CastChecked<UTexture2D>(GeneratedTexture.Get()))
	{
		// TODO: do not prompt for saving
		//ActualTexture->SetFlags(RF_Transient);

		if (!FImageUtils::GetTexture2DSourceImage(ActualTexture, BodyColorImage))
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("DCCExportFailure_InvalidGeneratedTexture", "No source data for the generated baked body texture"));
			return false;
		}
	}
	else
	{
		FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("DCCExportFailure_NoGeneratedTexture", "Failed to generate baked body texture"));
		return false;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE

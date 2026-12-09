// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeCoreMLModelDataFactory.h"

#include "Editor.h"
#include "Misc/Paths.h"
#include "NNEModelData.h"
#include "NNERuntimeCoreMLLog.h"
#include "NNERuntimeCoreMLUtils.h"
#include "Subsystems/ImportSubsystem.h"

UNNERuntimeCoreMLModelDataFactory::UNNERuntimeCoreMLModelDataFactory(const FObjectInitializer& ObjectInitializer) : UFactory(ObjectInitializer)
{
	bCreateNew = false;
	bEditorImport = true;
	bImportDirectory = true;
	SupportedClass = UNNEModelData::StaticClass();
	ImportPriority = DefaultImportPriority;
	Formats.Add(TEXT("mlmodel;Core ML model format"));
}

UObject* UNNERuntimeCoreMLModelDataFactory::FactoryCreateBinary(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, const TCHAR* Type, const uint8*& Buffer, const uint8* BufferEnd, FFeedbackContext* Warn)
{
	SCOPED_NAMED_EVENT_TEXT("UNNERuntimeCoreMLModelDataFactory::FactoryCreateBinary", FColor::Magenta);

	GEditor->GetEditorSubsystem<UImportSubsystem>()->BroadcastAssetPreImport(this, InClass, InParent, InName, Type);

	TConstArrayView64<uint8> Data{ Buffer, BufferEnd - Buffer };
	UNNEModelData* ModelData = NewObject<UNNEModelData>(InParent, InClass, InName, Flags);
	ModelData->Init(Type, Data);

	GEditor->GetEditorSubsystem<UImportSubsystem>()->BroadcastAssetPostImport(this, ModelData);
	return ModelData;
}

UObject* UNNERuntimeCoreMLModelDataFactory::FactoryCreateDirectory(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, const FString& DirectoryName, const TCHAR* Parms, FFeedbackContext* Warn, bool& bOutOperationCanceled)
{
	SCOPED_NAMED_EVENT_TEXT("UNNERuntimeCoreMLModelDataFactory::FactoryCreateDirectory", FColor::Magenta);

	TArray64<uint8> Data;
	if (!UE::NNERuntimeCoreML::LoadDirectoryToArray(Data, *DirectoryName))
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Failed to load folder '%ls' to array", *DirectoryName);
		return nullptr;
	}
	const uint8* DataPtr = Data.GetData();
	const FString FileExtension = FPaths::GetExtension(DirectoryName);
	return FactoryCreateBinary(InClass, InParent, InName, Flags, nullptr, *FileExtension, DataPtr, DataPtr + Data.Num(), Warn);
}

bool UNNERuntimeCoreMLModelDataFactory::FactoryCanImport(const FString& Filename)
{
	return Filename.EndsWith(TEXT(".mlmodel"));
}

bool UNNERuntimeCoreMLModelDataFactory::FactoryCanImportDirectory(const FString& Directory) const
{
	return Directory.EndsWith(TEXT(".mlpackage")) && FPaths::FileExists(Directory / TEXT("Manifest.json"));
}

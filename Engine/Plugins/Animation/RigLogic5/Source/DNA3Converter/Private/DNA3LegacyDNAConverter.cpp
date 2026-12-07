// Copyright Epic Games, Inc. All Rights Reserved.

#include "DNA3LegacyDNAConverter.h"

#include "DNA3Asset.h"
#include "DNA3AssetImportData.h"
#include "DNA3ByteSource.h"
#include "DNA3CoordinateConvention.h"
#include "DNA3CoordinateSystem.h"
#include "DNA3Editor.h"
#include "DNA3Image.h"
#include "DNA3ImportOptions.h"
#include "DNA3ImportSteps.h"
#include "DNA3Module.h"
#include "DNA3VendoredRevisions.h"
#include "DNA.h"
#include "DNAAsset.h"
#include "DNAAssetUserData.h"
#include "DNACommon.h"
#include "DNAUtils.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/PlatformTime.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Templates/Casts.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include <arrayview/ArrayView.h>
#include <dna3tools/Convert.h>
#include <pma/ScopedPtr.h>
#include <trio/streams/MemoryStream.h>

#include <cstddef>

namespace UE::DNA3Editor::Private
{
	// EDirection's values are EDNA3AxisDirection's.
	static_assert(static_cast<int32>(EDirection::Left) == static_cast<int32>(EDNA3AxisDirection::Left));
	static_assert(static_cast<int32>(EDirection::Right) == static_cast<int32>(EDNA3AxisDirection::Right));
	static_assert(static_cast<int32>(EDirection::Up) == static_cast<int32>(EDNA3AxisDirection::Up));
	static_assert(static_cast<int32>(EDirection::Down) == static_cast<int32>(EDNA3AxisDirection::Down));
	static_assert(static_cast<int32>(EDirection::Front) == static_cast<int32>(EDNA3AxisDirection::Front));
	static_assert(static_cast<int32>(EDirection::Back) == static_cast<int32>(EDNA3AxisDirection::Back));

	// The legacy DNA a legacy object holds: its reader, and the legacy asset whose configuration it is held under -
	// none for the RigLogic plugin's older asset user data, which has no configuration.
	struct FLegacyDNA
	{
		TSharedPtr<IDNAReader> Reader;
		const UDNA* Asset = nullptr;
	};

	static FLegacyDNA LegacyDNAOf(UObject* LegacyObject)
	{
		UDNA* Legacy = Cast<UDNA>(LegacyObject);
		if (USkeletalMesh* Mesh = Cast<USkeletalMesh>(LegacyObject))
		{
			const UDNAAssetUserData* UserData = Mesh->GetAssetUserData<UDNAAssetUserData>();
			Legacy = UserData != nullptr ? UserData->DNAAsset.Get() : nullptr;
			if (Legacy == nullptr)
			{
				UDNAAsset* Older = Mesh->GetAssetUserData<UDNAAsset>();
				return {Older != nullptr ? Older->GetDNAReader() : nullptr, nullptr};
			}
		}
		return {Legacy != nullptr ? Legacy->GetDNAReader() : nullptr, Legacy};
	}
}

FDNA3LegacyDNAConverter::FDNA3LegacyDNAConverter() :
	HalfRotationTolerance(dna3tools::kDefaultHalfRotationTolerance)
{
}

bool FDNA3LegacyDNAConverter::HasLegacyDNA(UObject* LegacyObject)
{
	return UE::DNA3Editor::Private::LegacyDNAOf(LegacyObject).Reader.IsValid();
}

TOptional<FDNA3CoordinateSystem> FDNA3LegacyDNAConverter::ConfiguredSystemOf(const FDNAConfig& Config)
{
	const auto IsAxis = [](EDirection Direction) { return static_cast<int32>(Direction) <= static_cast<int32>(EDirection::Back); };
	const auto IsSign = [](ERotationDirection Direction) { return Direction == ERotationDirection::Positive || Direction == ERotationDirection::Negative; };
	const FCoordinateSystem& Axes = Config.CoordinateSystem;
	const FRotationSign& Signs = Config.RotationSign;
	if (Config.CoordinateSystemTransformPolicy != ECoordinateSystemTransformPolicy::Transform ||
		!IsAxis(Axes.XAxis) || !IsAxis(Axes.YAxis) || !IsAxis(Axes.ZAxis) ||
		!IsSign(Signs.XAxis) || !IsSign(Signs.YAxis) || !IsSign(Signs.ZAxis) ||
		(Config.FaceWindingOrder != EFaceWindingOrder::CCW && Config.FaceWindingOrder != EFaceWindingOrder::CW))
	{
		return {};
	}
	const auto Axis = [](EDirection Direction) { return static_cast<EDNA3AxisDirection>(Direction); };
	const auto Sign = [](ERotationDirection Direction) { return Direction == ERotationDirection::Negative ? EDNA3RotationDirection::Negative : EDNA3RotationDirection::Positive; };
	FDNA3CoordinateSystem System;
	System.XAxis = Axis(Axes.XAxis);
	System.YAxis = Axis(Axes.YAxis);
	System.ZAxis = Axis(Axes.ZAxis);
	System.XRotation = Sign(Signs.XAxis);
	System.YRotation = Sign(Signs.YAxis);
	System.ZRotation = Sign(Signs.ZAxis);
	System.FaceWinding = Config.FaceWindingOrder == EFaceWindingOrder::CW ? EDNA3FaceWinding::Clockwise : EDNA3FaceWinding::CounterClockwise;
	return System;
}

FDNA3ImportSource FDNA3LegacyDNAConverter::ConvertSource(const FString& Name, TConstArrayView<uint8> LegacyDNA, FFeedbackContext* Warn) const
{
	using namespace UE::DNA3Editor::Private;

	const double ReadStart = FPlatformTime::Seconds();
	FDNA3ImportSource Source;
	Source.Filename = Name;

	pma::MemoryResource* MemRes = FDNA3Module::Get().GetMemoryResources()->Get(EDNA3MemoryCategory::Scratch);
	dna3tools::ImportConfig Config;
	Config.pruneDeltas = bPruneDeltas;
	Config.rewriteHalfRotationsAsTwists = true;
	Config.halfRotationTolerance = HalfRotationTolerance;
	dna3tools::Report Report{MemRes};
	const av::ConstArrayView<char> Legacy{reinterpret_cast<const char*>(LegacyDNA.GetData()), static_cast<std::size_t>(LegacyDNA.Num())};
	pma::ScopedPtr<trio::MemoryStream> Stream = pma::makeScoped<trio::MemoryStream>(MemRes);
	const bool bConverted = dna3tools::convertDNAToDNA3Stream(Legacy, Stream.get(), &Report, &Config, MemRes);
	TArray<dna3tools::Report::Type> Types;
	for (std::size_t Index = 0; Index < Report.length(); ++Index)
	{
		UE_LOGF(LogDNA3Editor, Verbose, "%ls: %s %s", *Name, dna3tools::toString(Report.type(Index)), Report.where(Index).data());
		Types.AddUnique(Report.type(Index));
	}
	for (const dna3tools::Report::Type Type : Types)
	{
		ListCounted(Source.Conversion, UTF8_TO_TCHAR(dna3tools::toString(Type)), static_cast<int32>(Report.numEntries(Type)));
	}
	if (!bConverted)
	{
		Refuse(Source, ReadStart, FString::Printf(TEXT("%s: DNA3Tools refused the legacy DNA conversion"), *Name), Warn);
		return Source;
	}
	Source.DNA3ToolsRevision = TEXT(DNA3LIB_DNA3TOOLS_REVISION);
	TArray<uint8> ImageBytes = UE::DNA3Module::BytesOf(*Stream);
	if (ImageBytes.IsEmpty())
	{
		Refuse(Source, ReadStart, FString::Printf(TEXT("%s: the converted image is empty or past 2 GB"), *Name), Warn);
		return Source;
	}
	ImportAsRead(Source, MoveTemp(ImageBytes), ReadStart, Warn);
	return Source;
}

FDNA3ImportResult FDNA3LegacyDNAConverter::Convert(UObject* LegacyObject, UDNA3AssetFactory& Factory, FFeedbackContext* Warn) const
{
	using namespace UE::DNA3Editor::Private;

	const FLegacyDNA Legacy = LegacyDNAOf(LegacyObject);
	if (LegacyObject == nullptr || !Legacy.Reader.IsValid())
	{
		LogImportLine(Warn, ELogVerbosity::Error, FString::Printf(TEXT("%s: holds no legacy DNA to convert"), *GetPathNameSafe(LegacyObject)), LegacyObject);
		return FDNA3ImportResult();
	}
	// The name is checked in a package that stands, which the check neither makes nor changes.
	const UPackage* Beside = LegacyObject->GetOutermost();
	const FString Name = LegacyObject->GetName() + TEXT("_DNA3");
	UPackage* Standing = FindPackage(nullptr, *(FPackageName::GetLongPackagePath(Beside->GetName()) / Name));
	const bool bPackageStood = IsValid(Standing);
	const UObject* There = bPackageStood ? StaticFindObjectFast(UObject::StaticClass(), Standing, FName(*Name), EFindObjectFlags::None, RF_NoFlags, EInternalObjectFlags::Garbage) : nullptr;
	const UDNA3Asset* Earlier = Cast<UDNA3Asset>(There);
	if (There != nullptr && (Earlier == nullptr || Earlier->AssetImportData == nullptr || Earlier->AssetImportData->ConvertedFrom.IsNull()))
	{
		LogImportLine(Warn, ELogVerbosity::Error, FString::Printf(TEXT("%s: %s is no conversion of a legacy DNA; nothing is converted over it"), *LegacyObject->GetPathName(), *There->GetPathName()), There);
		return FDNA3ImportResult();
	}

	// Held through the dialog, under which the garbage collector may run.
	const TStrongObjectPtr<UDNA3ImportOptions> Options(NewObject<UDNA3ImportOptions>(GetTransientPackage()));
	TArray<uint8> LegacyBytes;
	SaveDNAToBuffer(Legacy.Reader.Get(), EDNADataLayer::All, LegacyBytes);
	FDNA3ImportSource Source = ConvertSource(LegacyObject->GetPathName(), LegacyBytes, Warn);
	Source.ConvertedFrom = FSoftObjectPath(LegacyObject);
	const TOptional<FDNA3CoordinateSystem> Configured = Legacy.Asset != nullptr ? ConfiguredSystemOf(Legacy.Asset->DNAConfig) : TOptional<FDNA3CoordinateSystem>();
	if (Configured.IsSet())
	{
		Options->CoordinateSystem = *Configured;
	}
	else if (Source.Image.IsValid())
	{
		const FDNA3LockedImage Locked = Source.Image->TryLock();
		if (FragmentsOf(Locked.GetDNA()).Num() > 0)
		{
			Options->CoordinateSystem = SystemOf(*FragmentsOf(Locked.GetDNA())[0]);
		}
	}
	// A refused source the dialog is not to show has logged its refusal.
	if (!Source.Image.IsValid() && !Factory.IsInteractiveImport())
	{
		return FDNA3ImportResult();
	}
	// The asset's package is made, or taken up again, only for an import that goes ahead; one this conversion
	// made is left as garbage where that import makes nothing.
	UPackage* Package = nullptr;
	const auto MakePackage = [&Package, Beside, &Name]() -> UObject*
	{
		Package = PackageBeside(*Beside, Name);
		return Package;
	};
	const FDNA3ImportResult Imported = Factory.ImportInteractive(Source, *Options, UDNA3Asset::StaticClass(), MakePackage, FName(*Name), RF_Public | RF_Standalone | (Beside->GetFlags() & RF_Transient), nullptr, Warn);
	if (Imported.Asset == nullptr)
	{
		if (Package != nullptr && !bPackageStood)
		{
			Package->ClearFlags(RF_Public | RF_Standalone);
			Package->MarkAsGarbage();
		}
		return Imported;
	}
	if (!Configured.IsSet())
	{
		UE_LOGF(LogDNA3Editor, Log, "%ls: no legacy configuration names its coordinate system; the one its DNA declares was offered", *LegacyObject->GetPathName());
	}
	if (Imported.bCreated && Imported.Asset->IsAsset())
	{
		FAssetRegistryModule::AssetCreated(Imported.Asset);
	}
	return Imported;
}

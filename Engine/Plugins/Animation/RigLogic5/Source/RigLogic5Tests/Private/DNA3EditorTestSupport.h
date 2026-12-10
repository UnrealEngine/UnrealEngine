// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "DNA.h"
#include "DNA3Asset.h"
#include "DNA3CoordinateSystem.h"
#include "DNA3Editor.h"
#include "DNA3Image.h"
#include "DNACommon.h"
#include "RL5AuthoredRig.h"
#include "SDNA3CoordinateSystem.h"

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "IDetailTreeNode.h"
#include "Layout/ChildrenBase.h"
#include "Logging/LogVerbosity.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "PropertyHandle.h"
#include "UnrealEngine.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/SWidget.h"

#include <dna/BinaryStreamWriter.h>
#include <dna3/DNA.h>
#include <dna3/Types.h>
#include <dna3/types/Aliases.h>
#include <pma/ScopedPtr.h>
#include <tdm/Types.h>
#include <trio/streams/MemoryStream.h>

namespace UE::DNA3Editor::TestSupport
{
	// The Canonical save of DNA; empty, with an error, where the save refuses.
	inline TArray<uint8> CanonicalBytes(FAutomationTestBase& Test, dna3::DNA& DNA)
	{
		TArray<uint8> Bytes;
		auto Stream = pma::makeScoped<dna3::MemoryStream>(FDNA3ImageTestSeam::GetMemoryResources()->Get(EDNA3MemoryCategory::Scratch));
		if (!DNA.save(Stream.get(), dna3::SavePolicy::Canonical))
		{
			Test.AddError(TEXT("the authored image does not save"));
			return Bytes;
		}
		Bytes.Append(reinterpret_cast<const uint8*>(Stream->mappedData()), static_cast<int32>(Stream->mappedSize()));
		return Bytes;
	}

	// The declaration of a rig authored in memory, as a rig's file states its own: left, up, front; positive
	// rotations in the sequence XYZ; counter-clockwise faces; centimetres and degrees; one LOD.
	inline void DeclareLegacyRig(dna::BinaryStreamWriter& Writer)
	{
		Writer.setName("authored");
		Writer.setDBName("authored");
		Writer.setTranslationUnit(dna::TranslationUnit::cm);
		Writer.setRotationUnit(dna::RotationUnit::degrees);
		Writer.setCoordinateSystem({tdm::axis_dir::left, tdm::axis_dir::up, tdm::axis_dir::front});
		Writer.setRotationSequence(tdm::rot_seq::xyz);
		Writer.setRotationSign({tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
		Writer.setFaceWindingOrder(dna::FaceWindingOrder::ccw);
		Writer.setLODCount(1u);
		Writer.setDBMaxLOD(0u);
	}

	// The rig Writer holds, written into Stream, as bytes. Empty, with an error, when the writer gives none.
	inline TArray<uint8> WriteLegacyDNA(FAutomationTestBase& Test, dna::BinaryStreamWriter& Writer, trio::MemoryStream& Stream)
	{
		Writer.write();

		TArray<uint8> Bytes;
		Bytes.Append(reinterpret_cast<const uint8*>(Stream.mappedData()), static_cast<int32>(Stream.mappedSize()));
		if (Bytes.IsEmpty())
		{
			Test.AddError(TEXT("the legacy DNA writer gives no bytes"));
		}
		return Bytes;
	}

	// A legacy DNA authored in memory, so that no data fixture is needed: three joints in a chain, the second
	// at (1, 2, 3) from the first.
	inline TArray<uint8> AuthorLegacyDNA(FAutomationTestBase& Test)
	{
		pma::MemoryResource* MemRes = FDNA3ImageTestSeam::GetMemoryResources()->Get(EDNA3MemoryCategory::Scratch);
		auto Stream = pma::makeScoped<trio::MemoryStream>(MemRes);
		auto Writer = pma::makeScoped<dna::BinaryStreamWriter>(Stream.get(), MemRes);
		DeclareLegacyRig(*Writer);

		Writer->setJointName(0u, "j0");
		Writer->setJointName(1u, "j1");
		Writer->setJointName(2u, "j2");
		const std::uint16_t Hierarchy[] = {0u, 0u, 1u};
		Writer->setJointHierarchy(Hierarchy, 3u);
		const std::uint16_t Indices[] = {0u, 1u, 2u};
		Writer->setJointIndices(0u, Indices, 3u);
		Writer->setLODJointMapping(0u, 0u);
		const dna::Vector3 Translations[] = {{0.0f, 0.0f, 0.0f}, {1.0f, 2.0f, 3.0f}, {0.0f, 1.0f, 0.0f}};
		Writer->setNeutralJointTranslations(Translations, 3u);
		const dna::Vector3 Rotations[] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};
		Writer->setNeutralJointRotations(Rotations, 3u);
		return WriteLegacyDNA(Test, *Writer, *Stream);
	}

	// The system the tests author a rig in where they name no other, as the options name it: an import
	// under it stores such an image as read.
	inline FDNA3CoordinateSystem AuthoredSystem()
	{
		FDNA3CoordinateSystem System;
		System.XAxis = EDNA3AxisDirection::Right;
		System.YAxis = EDNA3AxisDirection::Up;
		System.ZAxis = EDNA3AxisDirection::Front;
		System.XRotation = EDNA3RotationDirection::Positive;
		System.YRotation = EDNA3RotationDirection::Positive;
		System.ZRotation = EDNA3RotationDirection::Positive;
		System.FaceWinding = EDNA3FaceWinding::CounterClockwise;
		return System;
	}

	inline void Release(UObject* Asset)
	{
		if (Asset != nullptr)
		{
			Asset->ClearFlags(RF_Public | RF_Standalone);
			Asset->MarkAsGarbage();
		}
	}

	inline TArray<uint8> ImageBytes(const UDNA3Asset* Asset)
	{
		const TSharedPtr<const FDNA3Image> Image = Asset != nullptr ? Asset->GetImage() : nullptr;
		return Image.IsValid() ? TArray<uint8>(Image->GetBytes()) : TArray<uint8>();
	}

	inline bool SameBytes(TConstArrayView<uint8> A, TConstArrayView<uint8> B)
	{
		return A.Num() == B.Num() && FMemory::Memcmp(A.GetData(), B.GetData(), A.Num()) == 0;
	}

	inline bool PackageStands(const TCHAR* PackageName)
	{
		return StaticFindObjectFast(UPackage::StaticClass(), nullptr, FName(PackageName), EFindObjectFlags::None, RF_NoFlags, EInternalObjectFlags::Garbage) != nullptr;
	}

	inline bool HoldsAnObject(const TCHAR* PackageName, const TCHAR* Name)
	{
		UPackage* Package = FindPackage(nullptr, PackageName);
		return Package != nullptr && StaticFindObjectFast(UObject::StaticClass(), Package, FName(Name), EFindObjectFlags::None, RF_NoFlags, EInternalObjectFlags::Garbage) != nullptr;
	}

	// A legacy DNA asset of the RigLogic plugin, in a package of its own, made as that plugin's import
	// factory makes one: initialized from a legacy file under Config and, for the legacy-compatible
	// configuration, put through the compatibility step the factory and the asset's PostLoad run, which
	// leaves the asset's reader in the source's system. Null, with the error, when it does not initialize.
	inline UDNA* MakeLegacyAsset(FAutomationTestBase& Test, const FString& LegacyPath, const TCHAR* Name, const FDNAConfig& Config)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/RigLogic5Tests/%s"), Name));
		Package->SetFlags(RF_Transient);
		UDNA* Legacy = NewObject<UDNA>(Package, FName(Name), RF_Public | RF_Standalone | RF_Transient);
		if (!Legacy->Init(LegacyPath, Config))
		{
			Test.AddError(FString::Printf(TEXT("%s does not initialize a legacy DNA asset"), *LegacyPath));
			Release(Legacy);
			return nullptr;
		}
		const FDNAConfig Compatible = FDNAConfig::Legacy();
		if (Legacy->DNAConfig.CoordinateSystem == Compatible.CoordinateSystem && Legacy->DNAConfig.RotationSign == Compatible.RotationSign &&
			Legacy->DNAConfig.RotationSequence == Compatible.RotationSequence && Legacy->DNAConfig.FaceWindingOrder == Compatible.FaceWindingOrder)
		{
			Legacy->RestoreLegacyUEMHCCompatibility();
		}
		return Legacy;
	}

	// Every member of System chosen in the widget, which is required.
	inline void ChooseAll(SDNA3CoordinateSystem* Widget, const FDNA3CoordinateSystem& System)
	{
		check(Widget != nullptr);
		for (int32 Member = 0; Member < SDNA3CoordinateSystem::NumMembers; ++Member)
		{
			Widget->Choose(static_cast<EDNA3CoordinateSystemMember>(Member), SDNA3CoordinateSystem::GetMember(System, static_cast<EDNA3CoordinateSystemMember>(Member)));
		}
	}

	// Bytes written under the project's intermediate directory for the length of a test.
	class FScopedFile
	{
	public:
		FScopedFile(FAutomationTestBase& Test, const TCHAR* Name, const TArray<uint8>& Bytes) :
			Path(FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("RigLogic5Tests"), Name))
		{
			if (Bytes.IsEmpty() || !FFileHelper::SaveArrayToFile(Bytes, *Path))
			{
				Test.AddError(FString::Printf(TEXT("%s does not write"), *Path));
				Path.Reset();
			}
		}

		~FScopedFile()
		{
			if (!Path.IsEmpty())
			{
				IFileManager::Get().Delete(*Path);
			}
		}

		FString Path;
	};

	// The lines LogDNA3Editor and LogDNA3 - FDNA3Image::Import's findings - get while in scope, the
	// categories showing lines down to Shown. LogDNA3 is not the editor module's to name: it is set by the
	// log command, and shows down to Log, its declared default, behind the scope.
	class FImportLog final : public FOutputDevice
	{
	public:
		struct FLine
		{
			FString Text;
			ELogVerbosity::Type Verbosity;
		};

		explicit FImportLog(ELogVerbosity::Type Shown) :
			ShownBefore(LogDNA3Editor.GetVerbosity())
		{
			LogDNA3Editor.SetVerbosity(Shown);
			StaticExec(nullptr, *FString::Printf(TEXT("Log LogDNA3 %s"), ::ToString(Shown)));
			GLog->AddOutputDevice(this);
		}

		virtual ~FImportLog() override
		{
			GLog->RemoveOutputDevice(this);
			StaticExec(nullptr, TEXT("Log LogDNA3 Log"));
			LogDNA3Editor.SetVerbosity(ShownBefore);
		}

		virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (Category == LogDNA3Editor.GetCategoryName() || Category == FName(TEXT("LogDNA3")))
			{
				const FScopeLock Lock(&LinesGuard);
				Lines.Add({Text, static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask)});
			}
		}

		// A line arrives on the thread that logs it, before the logging call returns; a device that
		// answers false gets it from the log's own thread at some later time.
		virtual bool CanBeUsedOnMultipleThreads() const override
		{
			return true;
		}

		TArray<FLine> Lines;

	private:
		FCriticalSection LinesGuard;
		ELogVerbosity::Type ShownBefore;
	};

	inline void CollectTagged(const TSharedRef<SWidget>& Widget, FName Tag, TArray<TSharedRef<SWidget>>& OutWidgets)
	{
		if (Widget->GetTag() == Tag)
		{
			OutWidgets.Add(Widget);
		}
		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			CollectTagged(Children->GetChildAt(Index), Tag, OutWidgets);
		}
	}

	// The widgets under Root bearing Tag, in the tree's order, as the type the tag is given to.
	template <typename WidgetType>
	TArray<TSharedRef<WidgetType>> Tagged(const TSharedRef<SWidget>& Root, FName Tag)
	{
		TArray<TSharedRef<SWidget>> Widgets;
		CollectTagged(Root, Tag, Widgets);
		TArray<TSharedRef<WidgetType>> Typed;
		for (const TSharedRef<SWidget>& Widget : Widgets)
		{
			Typed.Add(StaticCastSharedRef<WidgetType>(Widget));
		}
		return Typed;
	}

	// The row a details view gives the first property of the name under Nodes, searched depth first.
	inline TSharedPtr<IDetailTreeNode> FindRow(const TArray<TSharedRef<IDetailTreeNode>>& Nodes, FName PropertyName)
	{
		for (const TSharedRef<IDetailTreeNode>& Node : Nodes)
		{
			const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
			if (Handle.IsValid() && Handle->GetProperty() != nullptr && Handle->GetProperty()->GetFName() == PropertyName)
			{
				return Node;
			}
			TArray<TSharedRef<IDetailTreeNode>> Children;
			Node->GetChildren(Children);
			if (const TSharedPtr<IDetailTreeNode> Found = FindRow(Children, PropertyName))
			{
				return Found;
			}
		}
		return nullptr;
	}
}

#endif

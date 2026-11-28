// Copyright Epic Games, Inc. All Rights Reserved.

#include "PackageStoreOptimizer.h"
#include "Algo/HeapPop.h"
#include "Algo/HeapPush.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Serialization/BufferWriter.h"
#include "Serialization/BulkData.h"
#include "Serialization/LargeMemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "UObject/CookedScriptPathAliases.h"
#include "UObject/NameBatchSerialization.h"
#include "Containers/Map.h"
#include "Experimental/Graph/GraphConvert.h"
#include "UObject/UObjectHash.h"
#include "Interfaces/ITargetPlatform.h"
#include "UObject/Object.h"
#include "Serialization/MemoryReader.h"
#include "UObject/Package.h"
#include "UObject/PackageOffsetTableBuilder.h"
#include "Serialization/ZenPackageHeader.h"
#include "Misc/PackageName.h"
#include "Misc/SecureHash.h"
#include "Misc/StringBuilder.h"
#include "Serialization/LargeMemoryReader.h"
#include "VerseVM/VVMVerse.h"
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMGlobalProgram.h"
#include "VerseVM/VVMUniqueString.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogPackageStoreOptimizer, Log, All);

void FPackageStoreOptimizer::Initialize()
{
	FindScriptObjects();
}

void FPackageStoreOptimizer::Initialize(const FIoBuffer& ScriptObjectsBuffer)
{
	LoadScriptObjectsBuffer(ScriptObjectsBuffer);
}

FPackageStorePackage* FPackageStoreOptimizer::CreateMissingPackage(const FName& Name) const
{
	FPackageStorePackage* Package = new FPackageStorePackage();
	Package->Name = Name;
	Package->Id = FPackageId::FromName(Name);
	return Package;
}

FPackageStorePackage* FPackageStoreOptimizer::CreatePackageFromCookedHeader(const FName& Name, const FIoBuffer& CookedHeaderBuffer) const
{
	FPackageStorePackage* Package = new FPackageStorePackage();
	Package->Id = FPackageId::FromName(Name);
	Package->Name = Name;

	FCookedHeaderData CookedHeaderData = LoadCookedHeader(Name, CookedHeaderBuffer);
	if (!CookedHeaderData.Summary.bUnversioned)
	{
		FZenPackageVersioningInfo& VersioningInfo = Package->VersioningInfo.Emplace();
		VersioningInfo.ZenVersion = EZenPackageVersion::Latest;
		VersioningInfo.PackageVersion = CookedHeaderData.Summary.GetFileVersionUE();
		VersioningInfo.LicenseeVersion = CookedHeaderData.Summary.GetFileVersionLicenseeUE();
		VersioningInfo.CustomVersions = CookedHeaderData.Summary.GetCustomVersionContainer();
	}
	Package->PackageFlags = CookedHeaderData.Summary.GetPackageFlags();
	Package->SourceHeaderSize = CookedHeaderData.Summary.TotalHeaderSize;
	Package->CookedBulkDataStartOffset = CookedHeaderData.Summary.BulkDataStartOffset;
	for (int32 I = 0; I < CookedHeaderData.Summary.NamesReferencedFromExportDataCount; ++I)
	{
		Package->NameMapBuilder.AddName(CookedHeaderData.SummaryNames[I]);
	}

	Package->SoftPackageReferences = MoveTemp(CookedHeaderData.SoftPackageReferences);

	TArray<FPackageStorePackage::FUnresolvedImport> UnresolvedImports;
	TArray<FPackageStorePackage::FUnresolvedExport> UnresolvedExports;

	const int32 ImportCount = CookedHeaderData.ObjectImports.Num();
	const int32 ExportCount = CookedHeaderData.ObjectExports.Num();
	const int32 CellImportCount = CookedHeaderData.CellImports.Num();	
	const int32 CellExportCount = CookedHeaderData.CellExports.Num();

	UnresolvedImports.SetNum(ImportCount);
	UnresolvedExports.SetNum(ExportCount + CellExportCount);

	Package->Imports.SetNum(ImportCount);
	Package->Exports.SetNum(ExportCount);
	Package->CellImports.SetNum(CellImportCount);
	Package->CellExports.SetNum(CellExportCount);
	Package->ExportGraphNodes.Reserve((ExportCount + CellExportCount) * 2);

	ProcessImports(CookedHeaderData, Package, UnresolvedImports, UnresolvedExports);
	ProcessExports(CookedHeaderData, Package, UnresolvedImports, UnresolvedExports);
	ProcessPreloadDependencies(CookedHeaderData, Package);
	ProcessDataResources(CookedHeaderData, Package);
	ProcessRuntimeSections(CookedHeaderData, Package);

	CreateExportBundle(Package);

	FinalizePackageHeader(Package);

	return Package;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FPackageStoreOptimizer::FCookedHeaderData FPackageStoreOptimizer::LoadCookedHeader(const FName& PackageName, const FIoBuffer& CookedHeaderBuffer) const
{
	FCookedHeaderData CookedHeaderData;
	TArrayView<const uint8> MemView(CookedHeaderBuffer.Data(), CookedHeaderBuffer.DataSize());
	FMemoryReaderView Ar(MemView);

	FPackageFileSummary& Summary = CookedHeaderData.Summary;
	Summary.bAllowUnversionedInEditor = true;
	Ar << Summary;

	// A summary read that stops early leaves the version unset, which would produce a package with no name map, imports or
	// soft references.
	if (Ar.IsError() || Summary.Tag != PACKAGE_FILE_TAG || Summary.IsFileVersionTooOld())
	{
		UE_LOGF(LogPackageStoreOptimizer, Fatal, "Failed to read the cooked package file summary of '%ls' (Tag 0x%08x, FileVersion %d, header size %llu).",
			*PackageName.ToString(), (uint32)Summary.Tag, Summary.GetFileVersionUE().ToValue(), CookedHeaderBuffer.DataSize());
	}

	Ar.SetUseUnversionedPropertySerialization((CookedHeaderData.Summary.GetPackageFlags() & EPackageFlags::PKG_UnversionedProperties) != 0);
	Ar.SetFilterEditorOnly((CookedHeaderData.Summary.GetPackageFlags() & EPackageFlags::PKG_FilterEditorOnly) != 0);

	if (Summary.NameCount > 0)
	{
		Ar.Seek(Summary.NameOffset);

		FNameEntrySerialized NameEntry(ENAME_LinkerConstructor);

		CookedHeaderData.SummaryNames.Reserve(Summary.NameCount);
		for (int32 I = 0; I < Summary.NameCount; ++I)
		{
			Ar << NameEntry;
			CookedHeaderData.SummaryNames.Add(NameEntry);
		}
	}

	class FNameReaderProxyArchive
		: public FArchiveProxy
	{
	public:
		using FArchiveProxy::FArchiveProxy;

		FNameReaderProxyArchive(FArchive& InAr, const TArray<FName>& InNameMap)
			: FArchiveProxy(InAr)
			, NameMap(InNameMap)
		{
			// Replicate the filter editor only state of the InnerArchive as FArchiveProxy will
			// not intercept it.
			FArchive::SetFilterEditorOnly(InAr.IsFilterEditorOnly());
		}

		FArchive& operator<<(FName& Name) override
		{
			int32 NameIndex = 0;
			int32 Number = 0;
			InnerArchive << NameIndex << Number;

			if (!NameMap.IsValidIndex(NameIndex))
			{
				UE_LOGF(LogPackageStoreOptimizer, Fatal, "Bad name index %i/%i", NameIndex, NameMap.Num());
			}

			const FName& MappedName = NameMap[NameIndex];
			Name = FName::CreateFromDisplayId(MappedName.GetDisplayIndex(), Number);

			return *this;
		}

	private:
		const TArray<FName>& NameMap;
	};
	FNameReaderProxyArchive ProxyAr(Ar, CookedHeaderData.SummaryNames);

	if (Summary.ImportCount > 0)
	{
		CookedHeaderData.ObjectImports.Reserve(Summary.ImportCount);
		ProxyAr.Seek(Summary.ImportOffset);
		for (int32 I = 0; I < Summary.ImportCount; ++I)
		{
			ProxyAr << CookedHeaderData.ObjectImports.AddDefaulted_GetRef();
		}
	}

	if (Summary.PreloadDependencyCount > 0)
	{
		CookedHeaderData.PreloadDependencies.Reserve(Summary.PreloadDependencyCount);
		ProxyAr.Seek(Summary.PreloadDependencyOffset);
		for (int32 I = 0; I < Summary.PreloadDependencyCount; ++I)
		{
			ProxyAr << CookedHeaderData.PreloadDependencies.AddDefaulted_GetRef();
		}
	}

	if (Summary.ExportCount > 0)
	{
		CookedHeaderData.ObjectExports.Reserve(Summary.ExportCount);
		ProxyAr.Seek(Summary.ExportOffset);
		for (int32 I = 0; I < Summary.ExportCount; ++I)
		{
			FObjectExport& ObjectExport = CookedHeaderData.ObjectExports.AddDefaulted_GetRef();
			ProxyAr << ObjectExport;
		}
	}

	if (Summary.CellImportCount > 0)
	{
		CookedHeaderData.CellImports.Reserve(Summary.CellImportCount);
		ProxyAr.Seek(Summary.CellImportOffset);
		for (int32 I = 0; I < Summary.CellImportCount; ++I)
		{
			FCellImport& CellImport = CookedHeaderData.CellImports.AddDefaulted_GetRef();
			ProxyAr << CellImport;
		}
	}

	if (Summary.CellExportCount > 0)
	{
		CookedHeaderData.CellExports.Reserve(Summary.CellExportCount);
		ProxyAr.Seek(Summary.CellExportOffset);
		for (int32 I = 0; I < Summary.CellExportCount; ++I)
		{
			FCellExport& CellExport = CookedHeaderData.CellExports.AddDefaulted_GetRef();
			ProxyAr << CellExport;
		}
	}

	if (Summary.SoftPackageReferencesCount > 0)
	{
		ProxyAr.Seek(Summary.SoftPackageReferencesOffset);
		CookedHeaderData.SoftPackageReferences.Reserve(Summary.SoftPackageReferencesCount);
		for (int32 I = 0; I < Summary.SoftPackageReferencesCount; ++I)
		{
			FName& SoftReference = CookedHeaderData.SoftPackageReferences.Emplace_GetRef();
			ProxyAr << SoftReference;
		}
	}

	if (Summary.DataResourceOffset > 0)
	{
		ProxyAr.Seek(Summary.DataResourceOffset);
		FObjectDataResource::Serialize(ProxyAr, CookedHeaderData.DataResources);
	}

#if WITH_OFFSET_TABLE
	if (Summary.HasOffsetTable())
	{
		// Only the primary block is in the header: the overflow block follows the exports and is rebased by CreatePackageBuffer
		bool bTableRead = Summary.OffsetTableOffset < CookedHeaderBuffer.DataSize();
		if (bTableRead)
		{
			Ar.Seek(Summary.OffsetTableOffset);
			bTableRead = CookedHeaderData.OffsetTable.ReadPrimary(Ar);
		}
		if (!bTableRead)
		{
			UE_LOGF(LogPackageStoreOptimizer, Fatal, "Failed to read the offset table of cooked package '%ls' at offset %u.",
				*PackageName.ToString(), Summary.OffsetTableOffset);
		}
	}
#endif

	return CookedHeaderData;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void FPackageStoreOptimizer::ResolveImport(FPackageStorePackage::FUnresolvedImport* Imports, FPackageStorePackage::FUnresolvedExport* Exports, const FObjectImport* ObjectImports, const FObjectExport* ObjectExports, const FName& PackageName, int32 LocalImportIndex) const
{
	FPackageStorePackage::FUnresolvedImport* Import = Imports + LocalImportIndex;
	if (Import->FullName.Len() == 0)
	{
		Import->FullName.Reserve(256);

		const FObjectImport* ObjectImport = ObjectImports + LocalImportIndex;
		if (ObjectImport->OuterIndex.IsNull())
		{
			FName ImportPackageName = ObjectImport->ObjectName;
			ImportPackageName.AppendString(Import->FullName);
			Import->FullName.ToLowerInline();
			Import->FullPath = Import->FullName;
			Import->FromPackageName = ImportPackageName;
			Import->FromPackageNameLen = Import->FullName.Len();
			Import->bIsScriptImport = Import->FullName.StartsWith(TEXT("/Script/"));
			Import->bIsImportOfPackage = true;
		}
		else if (ObjectImport->OuterIndex.IsImport())
		{
			const int32 OuterImportIndex = ObjectImport->OuterIndex.ToImport();
			ResolveImport(Imports, Exports, ObjectImports, ObjectExports, PackageName, OuterImportIndex);
			FPackageStorePackage::FUnresolvedImport* OuterImport = Imports + OuterImportIndex;
			check(OuterImport->FullName.Len() > 0);
			Import->bIsScriptImport = OuterImport->bIsScriptImport;
			Import->FullName.Append(OuterImport->FullName);
			Import->FullName.AppendChar(TEXT('/'));
			ObjectImport->ObjectName.AppendString(Import->FullName);
			Import->FullName.ToLowerInline();
			if (ObjectImport->HasPackageName())
			{
				ObjectImport->GetPackageName().AppendString(Import->FullPath);
				Import->FullPath.AppendChar(TEXT('/'));
				ObjectImport->ObjectName.AppendString(Import->FullPath);
				Import->FullPath.ToLowerInline();
				Import->FromPackageName = ObjectImport->GetPackageName();
				Import->FromPackageNameLen = ObjectImport->GetPackageName().ToString().Len();
			}
			else
			{
				Import->FullPath.Append(OuterImport->FullPath);
				Import->FullPath.AppendChar(TEXT('/'));
				ObjectImport->ObjectName.AppendString(Import->FullPath);
				Import->FullPath.ToLowerInline();
				Import->FromPackageName = OuterImport->FromPackageName;
				Import->FromPackageNameLen = OuterImport->FromPackageNameLen;
			}
		}
		else
		{
			check(ObjectImport->HasPackageName());
			int32 OuterExportIndex = ObjectImport->OuterIndex.ToExport();
			ResolveExport(Imports, Exports, ObjectImports, ObjectExports, PackageName, OuterExportIndex);
			FPackageStorePackage::FUnresolvedExport* OuterExport = Exports + OuterExportIndex;
			Import->FullName.Append(OuterExport->FullName);
			Import->FullName.AppendChar(TEXT('/'));
			ObjectImport->ObjectName.AppendString(Import->FullName);
			Import->FullName.ToLowerInline();
			ObjectImport->GetPackageName().AppendString(Import->FullPath);
			Import->FullPath.AppendChar(TEXT('/'));
			ObjectImport->ObjectName.AppendString(Import->FullPath);
			Import->FullPath.ToLowerInline();
			Import->FromPackageName = ObjectImport->GetPackageName();
			Import->FromPackageNameLen = ObjectImport->GetPackageName().ToString().Len();
		}
	}
}

void FPackageStoreOptimizer::AppendPathForPublicExportHash(UObject* Object, FStringBuilderBase& OutPath)
{
	if (!Object)
	{
		return;
	}
	if (!Object->GetOuter())
	{
		// Outermost package objects do not have a PublicExportHash Name; they use 0 for PublicExportHash
		// Write nothing for them.
		return;
	}

	constexpr int32 DirectorySeparatorLen = 1;
	const TCHAR DirectorySeparatorChar = '/';

	TArray<FName, TInlineAllocator<10>> PathNames;
	int32 PathNameLen = 0;
	for (UObject* Iter = Object; Iter->GetOuter(); Iter = Iter->GetOuter())
	{
		FName PathName = Iter->GetFName();
		PathNames.Add(PathName);
		PathNameLen += PathName.GetStringLength() + DirectorySeparatorLen;
	}
	if (PathNameLen <= 1)
	{
		// We should be writing at least 2 characters: /<LeafName>. Write nothing if we find an empty LeafName.
		return;
	}

	int32 InitialLength = OutPath.Len();
	for (FName PathName : ReverseIterate(PathNames))
	{
		OutPath << DirectorySeparatorChar << PathName;
	}

	// Down-case the characters we wrote; public export hash is based on lower-case
	TCHAR* OutPathData = OutPath.GetData();
	int32 NewLength = OutPath.Len();
	for (int32 N = InitialLength; N < NewLength; ++N)
	{
		OutPathData[N] = FChar::ToLower(OutPathData[N]);
	}
}

bool FPackageStoreOptimizer::TryGetPublicExportHash(FStringView PackageRelativeExportPath, uint64& OutPublicExportHash)
{
	OutPublicExportHash = 0;

	// PackageRelativeExportHash should have been generated by GetNameForPublicExportHash or an equivalent function
	if (PackageRelativeExportPath.Len() == 0 || // PublicExportHash is not defined for the UPackage object
		PackageRelativeExportPath.Len() == 1 || // An object with an empty leaf name is an error, but we ignore it and treat it the same as a package
		PackageRelativeExportPath[0] != '/') // Invalid string; GetNameForPublicExportHash starts every relative path with /
	{
		return false;
	}

	OutPublicExportHash = GetPublicExportHash(PackageRelativeExportPath);
	return true;
}

uint64 FPackageStoreOptimizer::GetPublicExportHash(FStringView PackageRelativeExportPath)
{
	check(PackageRelativeExportPath.Len() > 1);
	check(PackageRelativeExportPath[0] == '/');
	return CityHash64(reinterpret_cast<const char*>(PackageRelativeExportPath.GetData() + 1), (PackageRelativeExportPath.Len() - 1) * sizeof(TCHAR));
}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
uint64 FPackageStoreOptimizer::GetCellExportHash(Verse::VUniqueString* VersePath)
{
	return GetCellExportHash(VersePath->AsStringView());
}
#endif
uint64 FPackageStoreOptimizer::GetCellExportHash(FUtf8StringView VersePath)
{
	return CityHash64(reinterpret_cast<const char*>(VersePath.GetData()), VersePath.Len());
}

void FPackageStoreOptimizer::ProcessImports(const FCookedHeaderData& CookedHeaderData, FPackageStorePackage* Package, TArray<FPackageStorePackage::FUnresolvedImport>& UnresolvedImports, TArray<FPackageStorePackage::FUnresolvedExport>& UnresolvedExports) const
{
	const int32 ImportCount = CookedHeaderData.ObjectImports.Num();
	const int32 CellImportCount = CookedHeaderData.CellImports.Num();

	TSet<FName> ImportedPackageNames;
	for (int32 ImportIndex = 0; ImportIndex < ImportCount; ++ImportIndex)
	{
		ResolveImport(UnresolvedImports.GetData(), UnresolvedExports.GetData(), CookedHeaderData.ObjectImports.GetData(), CookedHeaderData.ObjectExports.GetData(), Package->Name, ImportIndex);
		FPackageStorePackage::FUnresolvedImport& UnresolvedImport = UnresolvedImports[ImportIndex];
		if (!UnresolvedImport.bIsScriptImport)
		{
			if (UnresolvedImport.bIsImportOfPackage)
			{
				ImportedPackageNames.Add(UnresolvedImport.FromPackageName);
			}
		}
	}
	for (int32 CellImportIndex = 0; CellImportIndex < CellImportCount; ++CellImportIndex)
	{
		const FCellImport& CellImport = CookedHeaderData.CellImports[CellImportIndex];
		int32 ImportPackageIndex = CellImport.PackageIndex.ToImport();
		ResolveImport(UnresolvedImports.GetData(), UnresolvedExports.GetData(), CookedHeaderData.ObjectImports.GetData(), CookedHeaderData.ObjectExports.GetData(), Package->Name, ImportPackageIndex);
		FPackageStorePackage::FUnresolvedImport& PackageImport = UnresolvedImports[ImportPackageIndex];
		if (!PackageImport.bIsScriptImport)
		{
			ImportedPackageNames.Add(PackageImport.FromPackageName);
		}
	}
	Package->ImportedPackages.Reserve(ImportedPackageNames.Num());
	for (FName ImportedPackageName : ImportedPackageNames)
	{
		Package->ImportedPackages.Emplace(ImportedPackageName);
	}
	Algo::Sort(Package->ImportedPackages);

	for (int32 ImportIndex = 0; ImportIndex < ImportCount; ++ImportIndex)
	{
		FPackageStorePackage::FUnresolvedImport& UnresolvedImport = UnresolvedImports[ImportIndex];

		bool bImportFromPackage = !UnresolvedImport.bIsImportOfPackage;

		if (UnresolvedImport.bIsScriptImport)
		{
			FPackageObjectIndex ScriptObjectIndex = FPackageObjectIndex::FromScriptPath(UnresolvedImport.FullName);
			if (!ScriptObjectsMap.Contains(ScriptObjectIndex))
			{
				UE_LOGF(LogPackageStoreOptimizer, Warning, "Package '%ls' is referencing missing script import '%ls'", *Package->Name.ToString(), *UnresolvedImport.FullName);
			}
			Package->Imports[ImportIndex] = ScriptObjectIndex;
			bImportFromPackage = false;
		}

		if (bImportFromPackage)
		{
			bool bFoundPackageIndex = false;
			for (uint32 PackageIndex = 0, PackageCount = static_cast<uint32>(Package->ImportedPackages.Num()); PackageIndex < PackageCount; ++PackageIndex)
			{
				if (UnresolvedImport.FromPackageName == Package->ImportedPackages[PackageIndex].Name)
				{
					FStringView PackageRelativeName = FStringView(UnresolvedImport.FullPath).RightChop(UnresolvedImport.FromPackageNameLen);
					check(PackageRelativeName.Len());
					FPackageImportReference PackageImportRef(PackageIndex, Package->ImportedPublicExportHashes.Num());
					Package->Imports[ImportIndex] = FPackageObjectIndex::FromPackageImportRef(PackageImportRef);
					uint64 ExportHash = GetPublicExportHash(PackageRelativeName);
					Package->ImportedPublicExportHashes.Add(ExportHash);
					bFoundPackageIndex = true;
					break;
				}
			}
			check(bFoundPackageIndex);
		}
	}

	for (int32 CellImportIndex = 0; CellImportIndex < CellImportCount; ++CellImportIndex)
	{
		const FCellImport& CellImport = CookedHeaderData.CellImports[CellImportIndex];
		int32 ImportPackageIndex = CellImport.PackageIndex.ToImport();
		FPackageStorePackage::FUnresolvedImport& PackageImport = UnresolvedImports[ImportPackageIndex];
		if (PackageImport.bIsScriptImport)
		{
			FPackageObjectIndex ScriptCellIndex = FPackageObjectIndex::FromVersePath(CellImport.VersePath);
			if (!ScriptCellsMap.Contains(ScriptCellIndex))
			{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
				FUtf8StringView VersePathUtf8 = CellImport.VersePath->AsStringView();
#else
				FUtf8StringView VersePathUtf8 = CellImport.VersePath;
#endif
				FString VersePath = FString(VersePathUtf8);
				UE_LOGF(LogPackageStoreOptimizer, Warning, "Package '%ls' is referencing missing script import '%ls'", *Package->Name.ToString(), *VersePath);
			}
			Package->CellImports[CellImportIndex] = ScriptCellIndex;
		}
		else
		{
			bool bFoundPackageIndex = false;
			for (uint32 PackageIndex = 0, PackageCount = static_cast<uint32>(Package->ImportedPackages.Num()); PackageIndex < PackageCount; ++PackageIndex)
			{
				if (PackageImport.FromPackageName == Package->ImportedPackages[PackageIndex].Name)
				{
					FPackageImportReference PackageImportRef(PackageIndex, Package->ImportedPublicExportHashes.Num());
					Package->CellImports[CellImportIndex] = FPackageObjectIndex::FromPackageImportRef(PackageImportRef);
					uint64 CellExportHash = GetCellExportHash(CellImport.VersePath);
					Package->ImportedPublicExportHashes.Add(CellExportHash);
					bFoundPackageIndex = true;
					break;
				}
			}
			check(bFoundPackageIndex);
		}
	}
}

void FPackageStoreOptimizer::ResolveExport(FPackageStorePackage::FUnresolvedImport* Imports, FPackageStorePackage::FUnresolvedExport* Exports, const FObjectImport* ObjectImports, const FObjectExport* ObjectExports, const FName& PackageName, int32 LocalExportIndex) const
{
	FPackageStorePackage::FUnresolvedExport* Export = Exports + LocalExportIndex;
	if (Export->FullName.Len() == 0)
	{
		Export->FullName.Reserve(256);
		Export->FullPath.Reserve(256);
		const FObjectExport* ObjectExport = ObjectExports + LocalExportIndex;
		if (ObjectExport->OuterIndex.IsNull())
		{
			PackageName.AppendString(Export->FullName);
			Export->FullName.AppendChar(TEXT('/'));
			ObjectExport->ObjectName.AppendString(Export->FullName);
			Export->FullName.ToLowerInline();
			check(Export->FullName.Len() > 0);
			Export->FullPath = Export->FullName;
		}
		else
		{
			FString* OuterName = nullptr;
			if (ObjectExport->OuterIndex.IsExport())
			{
				int32 OuterExportIndex = ObjectExport->OuterIndex.ToExport();
				ResolveExport(Imports, Exports, ObjectImports, ObjectExports, PackageName, OuterExportIndex);
				OuterName = &Exports[OuterExportIndex].FullName;
				Export->FullPath.Append(*Exports[OuterExportIndex].FullPath);
				Export->FullPath.AppendChar(TEXT('/'));
				ObjectExport->ObjectName.AppendString(Export->FullPath);
				Export->FullPath.ToLowerInline();
			}
			else
			{
				check(Imports && ObjectImports);
				int32 OuterImportIndex = ObjectExport->OuterIndex.ToImport();
				ResolveImport(Imports, Exports, ObjectImports, ObjectExports, PackageName, OuterImportIndex);
				OuterName = &Imports[OuterImportIndex].FullName;
				Export->FullPath.Append(PackageName.ToString());
				if (OuterName->StartsWith(PackageName.ToString()))
				{
					FStringView PackageRelativeName = FStringView(*OuterName).RightChop(PackageName.ToString().Len());
					Export->FullPath += PackageRelativeName;
				}
				Export->FullPath.AppendChar(TEXT('/'));
				ObjectExport->ObjectName.AppendString(Export->FullPath);
				Export->FullPath.ToLowerInline();
			}

			check(OuterName && OuterName->Len() > 0);
			Export->FullName.Append(*OuterName);
			Export->FullName.AppendChar(TEXT('/'));
			ObjectExport->ObjectName.AppendString(Export->FullName);
			Export->FullName.ToLowerInline();
		}
	}
}

void FPackageStoreOptimizer::ProcessExports(const FCookedHeaderData& CookedHeaderData, FPackageStorePackage* Package, TArray<FPackageStorePackage::FUnresolvedImport>& UnresolvedImports, TArray<FPackageStorePackage::FUnresolvedExport>& UnresolvedExports) const
{
	const int32 ExportCount = CookedHeaderData.ObjectExports.Num();
	const int32 CellExportCount = CookedHeaderData.CellExports.Num();

	auto PackageObjectIdFromPackageIndex =
		[](const TArray<FPackageObjectIndex>& Imports, const FPackageIndex& PackageIndex) -> FPackageObjectIndex
	{
		if (PackageIndex.IsImport())
		{
			return Imports[PackageIndex.ToImport()];
		}
		if (PackageIndex.IsExport())
		{
			return FPackageObjectIndex::FromExportIndex(PackageIndex.ToExport());
		}
		return FPackageObjectIndex();
	};

	FString PackageNameStr = Package->Name.ToString();
	TMap<uint64, const FPackageStorePackage::FUnresolvedExport*> SeenPublicExportHashes;
	for (int32 ExportIndex = 0; ExportIndex < ExportCount; ++ExportIndex)
	{
		const FObjectExport& ObjectExport = CookedHeaderData.ObjectExports[ExportIndex];

		FPackageStorePackage::FExport& Export = Package->Exports[ExportIndex];
		FPackageStorePackage::FUnresolvedExport& UnresolvedExport = UnresolvedExports[ExportIndex];
		Export.ObjectName = ObjectExport.ObjectName;
		Export.ObjectFlags = ObjectExport.ObjectFlags;
		check(ObjectExport.SerialOffset >= Package->SourceHeaderSize);
		Export.SerialOffset = ObjectExport.SerialOffset - Package->SourceHeaderSize;
		Export.SerialSize = ObjectExport.SerialSize;
		Export.bNotForClient = ObjectExport.bNotForClient;
		Export.bNotForServer = ObjectExport.bNotForServer;
		Export.bIsPublic = (Export.ObjectFlags & (RF_Public | RF_GeneratePublicHash)) > 0 || ObjectExport.bGeneratePublicHash;
		ResolveExport(UnresolvedImports.GetData(), UnresolvedExports.GetData(), CookedHeaderData.ObjectImports.GetData(), CookedHeaderData.ObjectExports.GetData(), Package->Name, ExportIndex);
		if (Export.bIsPublic)
		{
			check(UnresolvedExport.FullPath.Len() > 0);
			check(UnresolvedExport.FullPath.StartsWith(PackageNameStr));
			FStringView PackageRelativeName = FStringView(UnresolvedExport.FullPath).RightChop(PackageNameStr.Len());
			check(PackageRelativeName.Len());
			Export.PublicExportHash = GetPublicExportHash(PackageRelativeName);
			const FPackageStorePackage::FUnresolvedExport* FindCollidingExport = SeenPublicExportHashes.FindRef(Export.PublicExportHash);
			if (FindCollidingExport)
			{
				UE_LOGF(LogPackageStoreOptimizer, Fatal, "Export hash collision in package \"%ls\": \"%ls\" and \"%ls", *PackageNameStr, PackageRelativeName.GetData(), *FindCollidingExport->FullPath);
			}
			SeenPublicExportHashes.Add(Export.PublicExportHash, &UnresolvedExport);
		}

		Export.OuterIndex = PackageObjectIdFromPackageIndex(Package->Imports, ObjectExport.OuterIndex);		
		Export.ClassIndex = PackageObjectIdFromPackageIndex(Package->Imports, ObjectExport.ClassIndex);
		Export.SuperIndex = PackageObjectIdFromPackageIndex(Package->Imports, ObjectExport.SuperIndex);
		Export.TemplateIndex = PackageObjectIdFromPackageIndex(Package->Imports, ObjectExport.TemplateIndex);

		for (uint8 CommandType = 0; CommandType < FExportBundleEntry::ExportCommandType_Count; ++CommandType)
		{
			FPackageStorePackage::FExportGraphNode& Node = Package->ExportGraphNodes.AddDefaulted_GetRef();
			Node.BundleEntry.CommandType = FExportBundleEntry::EExportCommandType(CommandType);
			Node.BundleEntry.LocalExportIndex = ExportIndex;
			Node.bIsPublic = Export.bIsPublic;
			Export.Nodes[CommandType] = &Node;
		}
	}

	TArrayView<FPackageStorePackage::FUnresolvedExport> UnresolvedCellExports = UnresolvedExports;
	UnresolvedCellExports.RightChopInline(ExportCount);
	for (int32 CellExportIndex = 0; CellExportIndex < CellExportCount; ++CellExportIndex)
	{
		const FCellExport& CellExport = CookedHeaderData.CellExports[CellExportIndex];

		FPackageStorePackage::FCellExport& Export = Package->CellExports[CellExportIndex];
		FPackageStorePackage::FUnresolvedExport& UnresolvedExport = UnresolvedCellExports[CellExportIndex];
		check(CellExport.SerialOffset >= Package->SourceHeaderSize);
		Export.SerialOffset = CellExport.SerialOffset - Package->SourceHeaderSize;
		Export.SerialLayoutSize = CellExport.SerialLayoutSize;
		Export.SerialSize = CellExport.SerialSize;
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
		FUtf8StringView VersePathUtf8 = CellExport.VersePath->AsStringView();
#else
		FUtf8StringView VersePathUtf8 = CellExport.VersePath;
#endif
		if (!VersePathUtf8.IsEmpty())
		{
			UnresolvedExport.FullName = FString(VersePathUtf8);
			Export.PublicExportHash = GetCellExportHash(CellExport.VersePath);
			if (const FPackageStorePackage::FUnresolvedExport* FindCollidingExport = SeenPublicExportHashes.FindRef(Export.PublicExportHash))
			{
				UE_LOGF(LogPackageStoreOptimizer, Fatal, "Export hash collision in package \"%ls\": \"%ls\" and \"%ls\"", *PackageNameStr, *UnresolvedExport.FullName, *FindCollidingExport->FullName);
			}
			SeenPublicExportHashes.Add(Export.PublicExportHash, &UnresolvedExport);
		}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
		Export.CppClassInfo = CellExport.CppClassInfo->Name;
#else
		Export.CppClassInfo = CellExport.CppClassInfo;
#endif

		for (uint8 CommandType = 0; CommandType < FExportBundleEntry::ExportCommandType_Count; ++CommandType)
		{
			FPackageStorePackage::FExportGraphNode& Node = Package->ExportGraphNodes.AddDefaulted_GetRef();
			Node.BundleEntry.CommandType = FExportBundleEntry::EExportCommandType(CommandType);
			Node.BundleEntry.LocalExportIndex = ExportCount + CellExportIndex;
			Export.Nodes[CommandType] = &Node;
		}
	}
}

void FPackageStoreOptimizer::ProcessPreloadDependencies(const FCookedHeaderData& CookedHeaderData, FPackageStorePackage* Package) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProcessPreloadDependencies);

	auto AddNodeDependency = [](FPackageStorePackage* Package, int32 FromExportIndex, FExportBundleEntry::EExportCommandType FromExportBundleCommandType, FPackageStorePackage::FExportGraphNode* ToNode)
	{
		FPackageStorePackage::FExportGraphNode* FromNode;
		if (FromExportIndex < Package->Exports.Num())
		{
			FPackageStorePackage::FExport& FromExport = Package->Exports[FromExportIndex];
			FromNode = FromExport.Nodes[FromExportBundleCommandType];
		}
		else
		{
			int32 CellExportIndex = FromExportIndex - Package->Exports.Num();
			FPackageStorePackage::FCellExport& FromExport = Package->CellExports[CellExportIndex];
			FromNode = FromExport.Nodes[FromExportBundleCommandType];
		}
		ToNode->InternalDependencies.Add(FromNode);
	};

	auto IsScriptImport = [](FPackageStorePackage* Package, int32 ImportIndex)
	{
		if (ImportIndex < Package->Imports.Num())
		{
			return Package->Imports[ImportIndex].IsScriptImport();
		}
		else
		{
			int32 CellImportIndex = ImportIndex - Package->Imports.Num();
			return Package->CellImports[CellImportIndex].IsScriptImport();
		}
	};

	TArray<FDependencyBundleHeader>& DependencyBundleHeaders = Package->GraphData.DependencyBundleHeaders;
	TArray<FDependencyBundleEntry>& DependencyBundleEntries = Package->GraphData.DependencyBundleEntries;

	for (int32 ExportIndex = 0; ExportIndex < Package->Exports.Num(); ++ExportIndex)
	{
		FPackageStorePackage::FExport& Export = Package->Exports[ExportIndex];
		const FObjectExport& ObjectExport = CookedHeaderData.ObjectExports[ExportIndex];

		AddNodeDependency(Package, ExportIndex, FExportBundleEntry::ExportCommandType_Create, Export.Nodes[FExportBundleEntry::ExportCommandType_Serialize]);

		FDependencyBundleHeader& DependencyBundleHeader = DependencyBundleHeaders.AddDefaulted_GetRef();
		FMemory::Memzero(&DependencyBundleHeader, sizeof(FDependencyBundleHeader));
		
		if (ObjectExport.FirstExportDependency >= 0)
		{
			DependencyBundleHeader.FirstEntryIndex = DependencyBundleEntries.Num();
			int32 StartIndex = ObjectExport.FirstExportDependency +
				ObjectExport.SerializationBeforeSerializationDependencies +
				ObjectExport.CreateBeforeSerializationDependencies +
				ObjectExport.SerializationBeforeCreateDependencies;
			for (int32 Index = StartIndex; Index < StartIndex + ObjectExport.CreateBeforeCreateDependencies; ++Index)
			{
				FPackageIndex Dep = CookedHeaderData.PreloadDependencies[Index];
				if (Dep.IsExport())
				{
					AddNodeDependency(Package, Dep.ToExport(), FExportBundleEntry::ExportCommandType_Create, Export.Nodes[FExportBundleEntry::ExportCommandType_Create]);
				}
				if (Dep.IsExport() || !IsScriptImport(Package, Dep.ToImport()))
				{
					DependencyBundleEntries.AddDefaulted_GetRef().LocalImportOrExportIndex = Dep;
					++DependencyBundleHeader.EntryCount[FExportBundleEntry::ExportCommandType_Create][FExportBundleEntry::ExportCommandType_Create];
				}
			}

			StartIndex = ObjectExport.FirstExportDependency +
				ObjectExport.SerializationBeforeSerializationDependencies +
				ObjectExport.CreateBeforeSerializationDependencies;
			for (int32 Index = StartIndex; Index < StartIndex + ObjectExport.SerializationBeforeCreateDependencies; ++Index)
			{
				FPackageIndex Dep = CookedHeaderData.PreloadDependencies[Index];
				if (Dep.IsExport())
				{
					AddNodeDependency(Package, Dep.ToExport(), FExportBundleEntry::ExportCommandType_Serialize, Export.Nodes[FExportBundleEntry::ExportCommandType_Create]);
				}
				if (Dep.IsExport() || !IsScriptImport(Package, Dep.ToImport()))
				{
					DependencyBundleEntries.AddDefaulted_GetRef().LocalImportOrExportIndex = Dep;
					++DependencyBundleHeader.EntryCount[FExportBundleEntry::ExportCommandType_Create][FExportBundleEntry::ExportCommandType_Serialize];
				}
			}
			
			StartIndex = ObjectExport.FirstExportDependency +
				ObjectExport.SerializationBeforeSerializationDependencies;
			for (int32 Index = StartIndex; Index < StartIndex + ObjectExport.CreateBeforeSerializationDependencies; ++Index)
			{
				FPackageIndex Dep = CookedHeaderData.PreloadDependencies[Index];
				if (Dep.IsExport())
				{
					AddNodeDependency(Package, Dep.ToExport(), FExportBundleEntry::ExportCommandType_Create, Export.Nodes[FExportBundleEntry::ExportCommandType_Serialize]);
				}
				if (Dep.IsExport() || !IsScriptImport(Package, Dep.ToImport()))
				{
					DependencyBundleEntries.AddDefaulted_GetRef().LocalImportOrExportIndex = Dep;
					++DependencyBundleHeader.EntryCount[FExportBundleEntry::ExportCommandType_Serialize][FExportBundleEntry::ExportCommandType_Create];
				}
			}

			StartIndex = ObjectExport.FirstExportDependency;
			for (int32 Index = StartIndex; Index < StartIndex + ObjectExport.SerializationBeforeSerializationDependencies; ++Index)
			{
				FPackageIndex Dep = CookedHeaderData.PreloadDependencies[Index];
				if (Dep.IsExport())
				{
					AddNodeDependency(Package, Dep.ToExport(), FExportBundleEntry::ExportCommandType_Serialize, Export.Nodes[FExportBundleEntry::ExportCommandType_Serialize]);
				}
				if (Dep.IsExport() || !IsScriptImport(Package, Dep.ToImport()))
				{
					DependencyBundleEntries.AddDefaulted_GetRef().LocalImportOrExportIndex = Dep;
					++DependencyBundleHeader.EntryCount[FExportBundleEntry::ExportCommandType_Serialize][FExportBundleEntry::ExportCommandType_Serialize];
				}
			}
		}
		else
		{
			DependencyBundleHeader.FirstEntryIndex = -1;
		}
	}

	for (int32 CellExportIndex = 0; CellExportIndex < Package->CellExports.Num(); ++CellExportIndex)
	{
		FPackageStorePackage::FCellExport& Export = Package->CellExports[CellExportIndex];
		const FCellExport& CellExport = CookedHeaderData.CellExports[CellExportIndex];

		int ExportIndex = Package->Exports.Num() + CellExportIndex;
		AddNodeDependency(Package, ExportIndex, FExportBundleEntry::ExportCommandType_Create, Export.Nodes[FExportBundleEntry::ExportCommandType_Serialize]);

		FDependencyBundleHeader& DependencyBundleHeader = DependencyBundleHeaders.AddDefaulted_GetRef();
		FMemory::Memzero(&DependencyBundleHeader, sizeof(FDependencyBundleHeader));

		if (CellExport.FirstExportDependency >= 0)
		{
			DependencyBundleHeader.FirstEntryIndex = DependencyBundleEntries.Num();

			int32 StartIndex = CellExport.FirstExportDependency +
				CellExport.SerializationBeforeSerializationDependencies;
			for (int32 Index = StartIndex; Index < StartIndex + CellExport.CreateBeforeSerializationDependencies; ++Index)
			{
				FPackageIndex Dep = CookedHeaderData.PreloadDependencies[Index];
				if (Dep.IsExport())
				{
					AddNodeDependency(Package, Dep.ToExport(), FExportBundleEntry::ExportCommandType_Create, Export.Nodes[FExportBundleEntry::ExportCommandType_Serialize]);
				}
				if (Dep.IsExport() || !IsScriptImport(Package, Dep.ToImport()))
				{
					DependencyBundleEntries.AddDefaulted_GetRef().LocalImportOrExportIndex = Dep;
					++DependencyBundleHeader.EntryCount[FExportBundleEntry::ExportCommandType_Serialize][FExportBundleEntry::ExportCommandType_Create];
				}
			}

			StartIndex = CellExport.FirstExportDependency;
			for (int32 Index = StartIndex; Index < StartIndex + CellExport.SerializationBeforeSerializationDependencies; ++Index)
			{
				FPackageIndex Dep = CookedHeaderData.PreloadDependencies[Index];
				if (Dep.IsExport())
				{
					AddNodeDependency(Package, Dep.ToExport(), FExportBundleEntry::ExportCommandType_Serialize, Export.Nodes[FExportBundleEntry::ExportCommandType_Serialize]);
				}
				if (Dep.IsExport() || !IsScriptImport(Package, Dep.ToImport()))
				{
					DependencyBundleEntries.AddDefaulted_GetRef().LocalImportOrExportIndex = Dep;
					++DependencyBundleHeader.EntryCount[FExportBundleEntry::ExportCommandType_Serialize][FExportBundleEntry::ExportCommandType_Serialize];
				}
			}
		}
		else
		{
			DependencyBundleHeader.FirstEntryIndex = -1;
		}
	}
}

void FPackageStoreOptimizer::ProcessDataResources(const FCookedHeaderData& CookedHeaderData, FPackageStorePackage* Package) const
{
	for (const FObjectDataResource& DataResource : CookedHeaderData.DataResources)
	{
		FZenBulkDataLookupTableEntry& Entry = Package->BulkDataLookupTable.AddDefaulted_GetRef();
		checkf(DataResource.SerialSize == DataResource.RawSize, TEXT("Compressed bulk data is not supported in cooked builds"));

		Entry.SerialOffset = DataResource.SerialOffset;
		Entry.DuplicateSerialOffset = DataResource.DuplicateSerialOffset;
		Entry.SerialSize = DataResource.SerialSize;
		Entry.Flags = DataResource.LegacyBulkDataFlags;
		Entry.CookedIndex = DataResource.CookedIndex;
	}
}

void FPackageStoreOptimizer::ProcessRuntimeSections(const FCookedHeaderData& CookedHeaderData, FPackageStorePackage* Package) const
{
#if WITH_OFFSET_TABLE
	const FPackageOffsetTable& CookedTable = CookedHeaderData.OffsetTable;
	const int64 OverflowOffset = CookedTable.GetOverflowOffset();
	if (OverflowOffset != 0 && OverflowOffset < Package->SourceHeaderSize)
	{
		UE_LOGF(LogPackageStoreOptimizer, Fatal, "The offset table overflow block of cooked package '%ls' is in its header (offset %lld).",
			*Package->Name.ToString(), OverflowOffset);
	}

	auto IsRuntimeSection = [](const FPackageOffsetTable::FSlot& Slot)
	{
		return FPackageOffsetTable::IsKnownRuntimeFourCc(FPackageOffsetTable::FFourCc(Slot.FourCc));
	};

	uint32 RuntimeSectionNum = 0;
	for (uint32 Index = 0; Index < CookedTable.Num(); ++Index)
	{
		const FPackageOffsetTable::FSlot Slot = CookedTable.Get(Index);
		if (!IsRuntimeSection(Slot))
		{
			continue;
		}
		if (Slot.Span.Offset < Package->SourceHeaderSize)
		{
			UE_LOGF(LogPackageStoreOptimizer, Fatal, "Runtime section '%.4s' of cooked package '%ls' is in its header (offset %lld).",
				Slot.FourCc, *Package->Name.ToString(), Slot.Span.Offset);
		}
		++RuntimeSectionNum;
	}

	// The Zen primary block holds exactly the runtime rows, then the rows FinalizePackageHeader adds for the header (the
	// required ones, and each of the others the package has something for), then the rows CreatePackageBuffer adds for the
	// bulkdata lookup table and the inline bulkdata payloads
	uint32 HeaderRowNum = 0;
	for (uint8 RowIndex = 0; RowIndex < uint8(EZenPackageRow::Count); ++RowIndex)
	{
		HeaderRowNum += FZenPackageHeader::IsRowRequired(EZenPackageRow(RowIndex)) ? 1 : 0;
	}
	HeaderRowNum += Package->VersioningInfo.IsSet() ? 1 : 0;
	HeaderRowNum += Package->CellImports.IsEmpty() ? 0 : 1;
	HeaderRowNum += Package->CellExports.IsEmpty() ? 0 : 1;
	HeaderRowNum += Package->BulkDataLookupTable.IsEmpty() ? 0 : 1;
	HeaderRowNum += HasInlineBulkData(Package) ? 1 : 0;
	Package->OffsetTable = FPackageOffsetTableBuilder(RuntimeSectionNum + HeaderRowNum, OverflowOffset);
	for (uint32 Index = 0; Index < CookedTable.Num(); ++Index)
	{
		if (const FPackageOffsetTable::FSlot Slot = CookedTable.Get(Index); IsRuntimeSection(Slot))
		{
			Package->OffsetTable.AddSpan(FPackageOffsetTable::FFourCc(Slot.FourCc), Slot.Span);
		}
	}
#endif
}

TArray<FPackageStorePackage::FExportGraphNode*> FPackageStoreOptimizer::SortExportGraphNodesInLoadOrder(FPackageStorePackage* Package, FExportGraphEdges& Edges) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SortExportGraphNodesInLoadOrder);
	int32 NodeCount = Package->ExportGraphNodes.Num();
	for (auto& KV : Edges)
	{
		FPackageStorePackage::FExportGraphNode* ToNode = KV.Value;
		++ToNode->IncomingEdgeCount;
	}

	auto NodeSorter = [](const FPackageStorePackage::FExportGraphNode* A, const FPackageStorePackage::FExportGraphNode* B)
	{
		if (A->bIsPublic != B->bIsPublic)
		{
			return A->bIsPublic;
		}
		if (A->BundleEntry.CommandType != B->BundleEntry.CommandType)
		{
			return A->BundleEntry.CommandType < B->BundleEntry.CommandType;
		}
		return A->BundleEntry.LocalExportIndex < B->BundleEntry.LocalExportIndex;
	};

	TArray<FPackageStorePackage::FExportGraphNode*> NodesWithNoIncomingEdges;
	NodesWithNoIncomingEdges.Reserve(NodeCount);
	for (FPackageStorePackage::FExportGraphNode& Node : Package->ExportGraphNodes)
	{
		if (Node.IncomingEdgeCount == 0)
		{
			NodesWithNoIncomingEdges.Add(&Node);
			Algo::HeapPush(NodesWithNoIncomingEdges, NodeSorter);
		}
	}

	TArray<FPackageStorePackage::FExportGraphNode*> LoadOrder;
	LoadOrder.Reserve(NodeCount);
	while (NodesWithNoIncomingEdges.Num())
	{
		Algo::HeapPop(NodesWithNoIncomingEdges, NodeSorter);
		FPackageStorePackage::FExportGraphNode* RemovedNode = NodesWithNoIncomingEdges.Pop(EAllowShrinking::No);
		LoadOrder.Add(RemovedNode);
		for (auto EdgeIt = Edges.CreateKeyIterator(RemovedNode); EdgeIt; ++EdgeIt)
		{
			FPackageStorePackage::FExportGraphNode* ToNode = EdgeIt.Value();
			check(ToNode->IncomingEdgeCount > 0);
			if (--ToNode->IncomingEdgeCount == 0)
			{
				NodesWithNoIncomingEdges.Add(ToNode);
				Algo::HeapPush(NodesWithNoIncomingEdges, NodeSorter);
			}
		}
	}
	if (LoadOrder.Num() != NodeCount)
	{
		// Unsorted nodes include downstream dependents of a cycle; condensation isolates the actual cycle members
		TArray<FPackageStorePackage::FExportGraphNode*> UnsortedNodes;
		TMap<FPackageStorePackage::FExportGraphNode*, UE::Graph::FVertex> VertexOfNode;
		for (FPackageStorePackage::FExportGraphNode& Node : Package->ExportGraphNodes)
		{
			if (Node.IncomingEdgeCount > 0)
			{
				VertexOfNode.Add(&Node, UnsortedNodes.Num());
				UnsortedNodes.Add(&Node);
			}
		}
		TArray<TArray<UE::Graph::FVertex>> EdgeLists;
		EdgeLists.SetNum(UnsortedNodes.Num());
		for (int32 FromVertex = 0; FromVertex < UnsortedNodes.Num(); ++FromVertex)
		{
			for (auto EdgeIt = Edges.CreateConstKeyIterator(UnsortedNodes[FromVertex]); EdgeIt; ++EdgeIt)
			{
				if (const UE::Graph::FVertex* ToVertex = VertexOfNode.Find(EdgeIt.Value()))
				{
					EdgeLists[FromVertex].Add(*ToVertex);
				}
			}
		}
		UE::Graph::FGraph UnsortedGraph = UE::Graph::ConvertToSingleBufferGraph(MoveTemp(EdgeLists));
		UE::Graph::FGraph CondensedGraph;
		UE::Graph::FMappingOneToMany CondensedVertexToUnsortedVertex;
		UE::Graph::TryConstructCondensationGraph(UnsortedGraph.EdgeLists, CondensedGraph, &CondensedVertexToUnsortedVertex, nullptr);

		TStringBuilder<512> CyclicNodes;
		auto AppendNode = [Package, &CyclicNodes](const FPackageStorePackage::FExportGraphNode& Node)
		{
			const int32 LocalExportIndex = static_cast<int32>(Node.BundleEntry.LocalExportIndex);
			CyclicNodes << TEXT(" ");
			if (Package->Exports.IsValidIndex(LocalExportIndex))
			{
				CyclicNodes << Package->Exports[LocalExportIndex].ObjectName;
			}
			else
			{
				CyclicNodes << TEXT("CellExport") << (LocalExportIndex - Package->Exports.Num());
			}
			CyclicNodes << (Node.BundleEntry.CommandType == FExportBundleEntry::ExportCommandType_Create ? TEXT("(Create)") : TEXT("(Serialize)"));
		};
		for (TConstArrayView<UE::Graph::FVertex> UnsortedVertices : CondensedVertexToUnsortedVertex.Mapping)
		{
			if (UnsortedVertices.Num() > 1 || (UnsortedVertices.Num() == 1 && UnsortedGraph.EdgeLists[UnsortedVertices[0]].Contains(UnsortedVertices[0])))
			{
				for (UE::Graph::FVertex UnsortedVertex : UnsortedVertices)
				{
					AppendNode(*UnsortedNodes[UnsortedVertex]);
				}
			}
		}
		if (CyclicNodes.Len() == 0)
		{
			for (const FPackageStorePackage::FExportGraphNode* Node : UnsortedNodes)
			{
				AppendNode(*Node);
			}
		}
		UE_LOGF(LogPackageStoreOptimizer, Fatal, "Cyclic export preload dependencies in package \"%ls\", exports in cycle:%ls", *Package->Name.ToString(), CyclicNodes.ToString());
	}
	return LoadOrder;
}

void FPackageStoreOptimizer::CreateExportBundle(FPackageStorePackage* Package) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CreateExportBundles);
	FExportGraphEdges Edges;
	for (FPackageStorePackage::FExportGraphNode& ExportGraphNode : Package->ExportGraphNodes)
	{
		for (FPackageStorePackage::FExportGraphNode* InternalDependency : ExportGraphNode.InternalDependencies)
		{
			Edges.Add(InternalDependency, &ExportGraphNode);
		}
	}
	TArray<FPackageStorePackage::FExportGraphNode*> LoadOrder = SortExportGraphNodesInLoadOrder(Package, Edges);
	for (FPackageStorePackage::FExportGraphNode* Node : LoadOrder)
	{
		Package->GraphData.ExportBundleEntries.Add(Node->BundleEntry);
	}
}

void FPackageStoreOptimizer::FinalizePackageHeader(FPackageStorePackage* Package) const
{
	FBufferWriter ImportedPublicExportHashesArchive(nullptr, 0, EBufferWriterFlags::AllowResize | EBufferWriterFlags::TakeOwnership);
	for (uint64 ImportedPublicExportHash : Package->ImportedPublicExportHashes)
	{
		ImportedPublicExportHashesArchive << ImportedPublicExportHash;
	}
	uint64 ImportedPublicExportHashesSize = ImportedPublicExportHashesArchive.Tell();

	FBufferWriter ImportMapArchive(nullptr, 0, EBufferWriterFlags::AllowResize | EBufferWriterFlags::TakeOwnership);
	for (FPackageObjectIndex Import : Package->Imports)
	{
		ImportMapArchive << Import;
	}
	uint64 ImportMapSize = ImportMapArchive.Tell();

	FBufferWriter ExportMapArchive(nullptr, 0, EBufferWriterFlags::AllowResize | EBufferWriterFlags::TakeOwnership);
	for (const FPackageStorePackage::FExport& Export : Package->Exports)
	{
		FExportMapEntry ExportMapEntry;
		ExportMapEntry.CookedSerialOffset = Export.SerialOffset;
		ExportMapEntry.CookedSerialSize = Export.SerialSize;
		Package->NameMapBuilder.MarkNameAsReferenced(Export.ObjectName);
		ExportMapEntry.ObjectName = Package->NameMapBuilder.MapName(Export.ObjectName);
		ExportMapEntry.PublicExportHash = Export.PublicExportHash;
		ExportMapEntry.OuterIndex = Export.OuterIndex;
		ExportMapEntry.ClassIndex = Export.ClassIndex;
		ExportMapEntry.SuperIndex = Export.SuperIndex;
		ExportMapEntry.TemplateIndex = Export.TemplateIndex;
		ExportMapEntry.ObjectFlags = Export.ObjectFlags;
		ExportMapEntry.FilterFlags = EExportFilterFlags::None;
		if (Export.bNotForClient)
		{
			ExportMapEntry.FilterFlags = EExportFilterFlags::NotForClient;
		}
		else if (Export.bNotForServer)
		{
			ExportMapEntry.FilterFlags = EExportFilterFlags::NotForServer;
		}

		ExportMapArchive << ExportMapEntry;
	}
	uint64 ExportMapSize = ExportMapArchive.Tell();

	FBufferWriter CellImportMapArchive(nullptr, 0, EBufferWriterFlags::AllowResize | EBufferWriterFlags::TakeOwnership);
	for (FPackageObjectIndex& CellImport : Package->CellImports)
	{
		CellImportMapArchive << CellImport;
	}
	uint64 CellImportMapSize = CellImportMapArchive.Tell();

	FBufferWriter CellExportMapArchive(nullptr, 0, EBufferWriterFlags::AllowResize | EBufferWriterFlags::TakeOwnership);
	for (const FPackageStorePackage::FCellExport& CellExport : Package->CellExports)
	{
		FCellExportMapEntry CellExportMapEntry;
		CellExportMapEntry.CookedSerialOffset = CellExport.SerialOffset;
		CellExportMapEntry.CookedSerialLayoutSize = CellExport.SerialLayoutSize;
		CellExportMapEntry.CookedSerialSize = CellExport.SerialSize;
		CellExportMapEntry.PublicExportHash = CellExport.PublicExportHash;
		Package->NameMapBuilder.MarkNameAsReferenced(CellExport.CppClassInfo);
		CellExportMapEntry.CppClassInfo = Package->NameMapBuilder.MapName(CellExport.CppClassInfo);

		CellExportMapArchive << CellExportMapEntry;
	}
	uint64 CellExportMapSize = CellExportMapArchive.Tell();

	FBufferWriter ExportBundleEntriesArchive(nullptr, 0, EBufferWriterFlags::AllowResize | EBufferWriterFlags::TakeOwnership);
	for (FExportBundleEntry BundleEntry : Package->GraphData.ExportBundleEntries)
	{
		ExportBundleEntriesArchive << BundleEntry;
	}
	uint64 ExportBundleEntriesSize = ExportBundleEntriesArchive.Tell();

	FBufferWriter DependencyBundleHeadersArchive(nullptr, 0, EBufferWriterFlags::AllowResize | EBufferWriterFlags::TakeOwnership);
	for (FDependencyBundleHeader DependencyBundleHeader : Package->GraphData.DependencyBundleHeaders)
	{
		DependencyBundleHeadersArchive << DependencyBundleHeader;
	}

	FBufferWriter DependencyBundleEntriesArchive(nullptr, 0, EBufferWriterFlags::AllowResize | EBufferWriterFlags::TakeOwnership);
	for (FDependencyBundleEntry DependencyBundleEntry : Package->GraphData.DependencyBundleEntries)
	{
		DependencyBundleEntriesArchive << DependencyBundleEntry;
	}

#if !WITH_OFFSET_TABLE
	uint64 GraphDataSize = DependencyBundleHeadersArchive.Tell() + DependencyBundleEntriesArchive.Tell();
#endif

	Package->NameMapBuilder.MarkNameAsReferenced(Package->Name);
	FMappedName MappedPackageName = Package->NameMapBuilder.MapName(Package->Name);

	FZenPackageImportedPackageNamesContainer ImportedPackageNamesContainer;
	ImportedPackageNamesContainer.Names.Reserve(Package->ImportedPackages.Num());
	for (const FPackageStorePackage::FImportedPackageRef& ImportedPackage : Package->ImportedPackages)
	{
		ImportedPackageNamesContainer.Names.Add(ImportedPackage.Name);
	}
	FBufferWriter ImportedPackagesArchive(nullptr, 0, EBufferWriterFlags::AllowResize | EBufferWriterFlags::TakeOwnership);
	ImportedPackagesArchive << ImportedPackageNamesContainer;
	uint64 ImportedPackagesSize = ImportedPackagesArchive.Tell();

	FBufferWriter NameMapArchive(nullptr, 0, EBufferWriterFlags::AllowResize | EBufferWriterFlags::TakeOwnership);
	SaveNameBatch(Package->NameMapBuilder.GetNameMap(), NameMapArchive);
	uint64 NameMapSize = NameMapArchive.Tell();

	FBufferWriter VersioningInfoArchive(nullptr, 0, EBufferWriterFlags::AllowResize | EBufferWriterFlags::TakeOwnership);
	if (Package->VersioningInfo.IsSet())
	{
		VersioningInfoArchive << Package->VersioningInfo.GetValue();
	}
	uint64 VersioningInfoSize = VersioningInfoArchive.Tell();

#if WITH_OFFSET_TABLE
	// The summary, the primary block, then the rows' spans in row order, each aligned for its elements. A row that is not
	// required is left out when it has nothing, as ProcessRuntimeSections counted. The bulkdata lookup table and the inline
	// bulkdata payloads are written after the export data by CreatePackageBuffer, which adds their rows.
	struct FHeaderRow
	{
		EZenPackageRow Row;
		FBufferWriter* Archive;
		uint64 Size;
		uint64 Alignment;
		uint64 Offset = 0;
	};
	const FHeaderRow AllRows[] = {
		{ EZenPackageRow::Versioning, &VersioningInfoArchive, VersioningInfoSize, 1 },
		{ EZenPackageRow::NameMap, &NameMapArchive, NameMapSize, 1 },
		{ EZenPackageRow::ImportedPublicExportHashes, &ImportedPublicExportHashesArchive, ImportedPublicExportHashesSize, alignof(uint64) },
		{ EZenPackageRow::ImportMap, &ImportMapArchive, ImportMapSize, alignof(FPackageObjectIndex) },
		{ EZenPackageRow::ExportMap, &ExportMapArchive, ExportMapSize, alignof(FExportMapEntry) },
		{ EZenPackageRow::CellImportMap, &CellImportMapArchive, CellImportMapSize, alignof(FPackageObjectIndex) },
		{ EZenPackageRow::CellExportMap, &CellExportMapArchive, CellExportMapSize, alignof(FCellExportMapEntry) },
		{ EZenPackageRow::ExportBundleEntries, &ExportBundleEntriesArchive, ExportBundleEntriesSize, alignof(FExportBundleEntry) },
		{ EZenPackageRow::DependencyBundleHeaders, &DependencyBundleHeadersArchive, uint64(DependencyBundleHeadersArchive.Tell()), alignof(FDependencyBundleHeader) },
		{ EZenPackageRow::DependencyBundleEntries, &DependencyBundleEntriesArchive, uint64(DependencyBundleEntriesArchive.Tell()), alignof(FDependencyBundleEntry) },
		{ EZenPackageRow::ImportedPackageNames, &ImportedPackagesArchive, ImportedPackagesSize, 1 },
	};
	static_assert(UE_ARRAY_COUNT(AllRows) + 2 == uint8(EZenPackageRow::Count));
	TArray<FHeaderRow, TInlineAllocator<UE_ARRAY_COUNT(AllRows)>> Rows;
	for (const FHeaderRow& HeaderRow : AllRows)
	{
		if (HeaderRow.Size > 0 || FZenPackageHeader::IsRowRequired(HeaderRow.Row))
		{
			Rows.Add(HeaderRow);
		}
	}

	FPackageOffsetTableBuilder& OffsetTable = Package->OffsetTable;
	uint64 HeaderSize = sizeof(FZenPackageSummary) + OffsetTable.GetPrimarySize();
	for (FHeaderRow& HeaderRow : Rows)
	{
		HeaderRow.Offset = Align(HeaderSize, HeaderRow.Alignment);
		HeaderSize = HeaderRow.Offset + HeaderRow.Size;
	}
	const uint64 RowsEnd = HeaderSize;

	// Everything after the header moves by HeaderSize - SourceHeaderSize. The cook aligned the overflow block for
	// FPackageOffsetTableView, so keep that shift a multiple of the alignment when there is one.
	if (OffsetTable.GetOverflowOffset() != 0)
	{
		HeaderSize += (uint64(Package->SourceHeaderSize) - HeaderSize) & (alignof(uint32) - 1);
	}

	// Only the kept runtime rows and the overflow pointer hold cooked offsets; the header's own rows are added after
	OffsetTable.Relocate(0, int64(HeaderSize) - int64(Package->SourceHeaderSize));
	for (const FHeaderRow& HeaderRow : Rows)
	{
		OffsetTable.AddSpan(FZenPackageHeader::GetRowFourCc(HeaderRow.Row), { .Offset = int64(HeaderRow.Offset), .Size = int64(HeaderRow.Size) });
	}

	Package->HeaderBuffer = FIoBuffer(HeaderSize);
	uint8* HeaderData = Package->HeaderBuffer.Data();
	FMemory::Memzero(HeaderData, HeaderSize);
	FZenPackageSummary* PackageSummary = reinterpret_cast<FZenPackageSummary*>(HeaderData);
	PackageSummary->HeaderSize = HeaderSize;
	PackageSummary->Name = MappedPackageName;
	PackageSummary->PackageFlags = Package->PackageFlags;

	FBufferWriter HeaderArchive(HeaderData, HeaderSize);
	HeaderArchive.Seek(sizeof(FZenPackageSummary));
	const uint32 PrimarySize = OffsetTable.WritePrimary(HeaderArchive);
	check(PrimarySize == OffsetTable.GetPrimarySize());
	for (const FHeaderRow& HeaderRow : Rows)
	{
		HeaderArchive.Seek(HeaderRow.Offset);
		HeaderArchive.Serialize(HeaderRow.Archive->GetWriterData(), HeaderRow.Size);
	}
	check(uint64(HeaderArchive.Tell()) == RowsEnd);
#else
	// The bulkdata lookup table is written after the export data by CreatePackageBuffer
	uint64 OffsetBeforePublicExportHashes =
		sizeof(FZenPackageSummary)
		+ VersioningInfoSize
		+ sizeof(FZenPackageCellOffsets)
		+ NameMapSize;

	uint64 AlignedOffsetBeforePublicExportHashes = Align(OffsetBeforePublicExportHashes, sizeof(uint64));

	uint64 HeaderSize =
		AlignedOffsetBeforePublicExportHashes
		+ ImportedPublicExportHashesSize
		+ ImportMapSize
		+ ExportMapSize
		+ CellImportMapSize
		+ CellExportMapSize
		+ ExportBundleEntriesSize
		+ GraphDataSize
		+ ImportedPackagesSize;

	// NOTE: FZenPackageSummary::OffsetTableOffset (was _Unused, before that CookedHeaderSize) has been unused since
	//       EUnrealEngineObjectUE5Version::DATA_RESOURCES that added the bulk/data resource table. It should ultimately be removed, until then
	//       freeze the FPackageFileSummary baseline impact on the SourceHeaderSize value it serializes at
	//       EUnrealEngineObjectUE5Version::OS_SUB_OBJECT_SHADOW_SERIALIZATION.
	// NOTE: EUnrealEngineObjectUE5Version::IMPORT_TYPE_HIERARCHIES adds two int32 fields to FPackageFileSummary. This increases the total header size by 8 bytes.
	// NOTE: operator<<(FStructuredArchive::FSlot Slot, FObjectImport& I) added unversioned cooked serialization of I.PackageName, i.e. two int32 fields for every import entry.
#if WITH_EDITORONLY_DATA
	constexpr size_t ExpectedPackageFileSummarySize = 360;
#else
	constexpr size_t ExpectedPackageFileSummarySize = 344;
#endif
	static_assert(sizeof(FPackageFileSummary) == ExpectedPackageFileSummarySize, "Any change to FPackageFileSummary serialization requires adjusting the offset below, transient changes can just update the size in this assert.");
	constexpr uint32 SourceHeaderSizeForImportTypeHierarchies = 8; // sizeof(ImportTypeHierarchiesCount) + sizeof(ImportTypeHierarchiesOffset) = 8
	const uint32 SourceHeaderSizeForImportPackageNames = 8 * Package->Imports.Num(); // sizeof(NameIndex) + sizeof(NameNumber) = 8
	const uint32 SourceHeaderSizeOffsetToMinimizePatchSize = SourceHeaderSizeForImportTypeHierarchies + SourceHeaderSizeForImportPackageNames;

	Package->HeaderBuffer = FIoBuffer(HeaderSize);
	uint8* HeaderData = Package->HeaderBuffer.Data();
	FMemory::Memzero(HeaderData, HeaderSize);
	FZenPackageSummary* PackageSummary = reinterpret_cast<FZenPackageSummary*>(HeaderData);
	PackageSummary->HeaderSize = HeaderSize;
	PackageSummary->Name = MappedPackageName;
	PackageSummary->PackageFlags = Package->PackageFlags;
	PackageSummary->OffsetTableOffset = Package->SourceHeaderSize - SourceHeaderSizeOffsetToMinimizePatchSize; // Was CookedHeaderSize / _Unused
	FBufferWriter HeaderArchive(HeaderData, HeaderSize);
	HeaderArchive.Seek(sizeof(FZenPackageSummary));

	if (Package->VersioningInfo.IsSet())
	{
		PackageSummary->bHasVersioningInfo = 1;
		HeaderArchive.Serialize(VersioningInfoArchive.GetWriterData(), VersioningInfoArchive.Tell());
	}
	else
	{
		PackageSummary->bHasVersioningInfo = 0;
	}

	FZenPackageCellOffsets* CellOffsets = HeaderArchive.SerializeUninitialized<FZenPackageCellOffsets>();

	HeaderArchive.Serialize(NameMapArchive.GetWriterData(), NameMapArchive.Tell());

	if (uint64 Pad=AlignedOffsetBeforePublicExportHashes-OffsetBeforePublicExportHashes; Pad > 0)
	{
		uint8 PadBytes[sizeof(uint64)] = {};
		HeaderArchive.Serialize(PadBytes, Pad);
	}
	check(HeaderArchive.Tell() == AlignedOffsetBeforePublicExportHashes);

	// raw arrays of 8-byte aligned items
	PackageSummary->ImportedPublicExportHashesOffset = HeaderArchive.Tell();
	HeaderArchive.Serialize(ImportedPublicExportHashesArchive.GetWriterData(), ImportedPublicExportHashesArchive.Tell());
	PackageSummary->ImportMapOffset = HeaderArchive.Tell();
	HeaderArchive.Serialize(ImportMapArchive.GetWriterData(), ImportMapArchive.Tell());
	PackageSummary->ExportMapOffset = HeaderArchive.Tell();
	HeaderArchive.Serialize(ExportMapArchive.GetWriterData(), ExportMapArchive.Tell());
	CellOffsets->CellImportMapOffset = HeaderArchive.Tell();
	HeaderArchive.Serialize(CellImportMapArchive.GetWriterData(), CellImportMapArchive.Tell());
	CellOffsets->CellExportMapOffset = HeaderArchive.Tell();
	HeaderArchive.Serialize(CellExportMapArchive.GetWriterData(), CellExportMapArchive.Tell());
	// raw arrays of 4-byte aligned items
	PackageSummary->ExportBundleEntriesOffset = HeaderArchive.Tell();
	HeaderArchive.Serialize(ExportBundleEntriesArchive.GetWriterData(), ExportBundleEntriesArchive.Tell());
	PackageSummary->DependencyBundleHeadersOffset = HeaderArchive.Tell();
	HeaderArchive.Serialize(DependencyBundleHeadersArchive.GetWriterData(), DependencyBundleHeadersArchive.Tell());
	PackageSummary->DependencyBundleEntriesOffset = HeaderArchive.Tell();
	HeaderArchive.Serialize(DependencyBundleEntriesArchive.GetWriterData(), DependencyBundleEntriesArchive.Tell());
	PackageSummary->ImportedPackageNamesOffset = HeaderArchive.Tell();
	HeaderArchive.Serialize(ImportedPackagesArchive.GetWriterData(), ImportedPackagesArchive.Tell());
	check(HeaderArchive.Tell() == PackageSummary->HeaderSize)
#endif // WITH_OFFSET_TABLE
}

#if WITH_OFFSET_TABLE
bool FPackageStoreOptimizer::HasInlineBulkData(const FPackageStorePackage* Package)
{
	for (const FZenBulkDataLookupTableEntry& Entry : Package->BulkDataLookupTable)
	{
		if (!FBulkData::HasFlags(static_cast<EBulkDataFlags>(Entry.Flags), BULKDATA_PayloadAtEndOfFile))
		{
			return true;
		}
	}
	return false;
}

void FPackageStoreOptimizer::RebaseOffsetTableOverflow(const FPackageStorePackage* Package, FIoBuffer& BundleBuffer)
{
	if (Package->OffsetTable.GetOverflowOffset() != 0)
	{
		// The overflow rows were copied with the exports and still hold cooked package offsets
		FMemoryReaderView BundleReader(BundleBuffer.GetView());
		BundleReader.Seek(sizeof(FZenPackageSummary));
		FPackageOffsetTable Table;
		const bool bTableRead = Table.Read(BundleReader);
		FPackageOffsetTableBuilder OffsetTable(Table);
		if (!bTableRead || !OffsetTable.CanRewrite())
		{
			UE_LOGF(LogPackageStoreOptimizer, Fatal, "Failed to rebase the offset table overflow rows of package '%ls'.", *Package->Name.ToString());
		}
		// FinalizePackageHeader already rebased the block's own offset, so only its rows move; a table from a read rewrites the
		// block at that offset
		check(OffsetTable.GetOverflowOffset() >= int64(Package->HeaderBuffer.DataSize()));
		OffsetTable.RelocateOverflow(int64(Package->HeaderBuffer.DataSize()) - int64(Package->SourceHeaderSize));
		FBufferWriter BundleWriter(BundleBuffer.Data(), BundleBuffer.DataSize());
		OffsetTable.WriteOverflow(BundleWriter);
	}
}
#endif

FIoBuffer FPackageStoreOptimizer::CreatePackageBuffer(const FPackageStorePackage* Package, const FIoBuffer& CookedExportsDataBuffer, const FIoBuffer& InlineBulkDataBuffer) const
{
	check(Package->HeaderBuffer.DataSize() > 0);

	// Layout:[Header][Exports][Pad to 8][int64 LookupTableSize][LookupTable][Inline payloads]
	// With the offset table its 'zbdm' row gives the lookup table's span and its 'zibd' row the inline payloads', so there
	// is no size before the table, and the export data can be followed by runtime sections and by the offset table's
	// overflow block.
	checkf(Package->CookedBulkDataStartOffset >= Package->SourceHeaderSize,
		TEXT("Package '%s' has BulkDataStartOffset=%lld before the end of the cooked header (SourceHeaderSize=%u)"),
		*Package->Name.ToString(), Package->CookedBulkDataStartOffset, Package->SourceHeaderSize);
#if WITH_OFFSET_TABLE
	// A save writes the overflow block after BulkDataStartOffset. It stays with the export data, which is then all of
	// CookedExportsDataBuffer: inline payloads following an overflow block in the same buffer are not supported.
	const uint64 CookedExportsSize = Package->OffsetTable.GetOverflowOffset() != 0
		? CookedExportsDataBuffer.DataSize()
		: static_cast<uint64>(Package->CookedBulkDataStartOffset - Package->SourceHeaderSize);
#else
	const uint64 CookedExportsSize = static_cast<uint64>(Package->CookedBulkDataStartOffset - Package->SourceHeaderSize);
#endif
	checkf(CookedExportsSize <= CookedExportsDataBuffer.DataSize(),
		TEXT("Package '%s' has %llu bytes of cooked export data but BulkDataStartOffset=%lld and SourceHeaderSize=%u"),
		*Package->Name.ToString(), CookedExportsDataBuffer.DataSize(), Package->CookedBulkDataStartOffset, Package->SourceHeaderSize);
	checkf(InlineBulkDataBuffer.DataSize() == 0 || CookedExportsSize == CookedExportsDataBuffer.DataSize(),
		TEXT("Package '%s' has inline bulkdata in a separate buffer and following the cooked export data"), *Package->Name.ToString());

	const FMemoryView InlinePayloads = InlineBulkDataBuffer.DataSize() > 0
		? InlineBulkDataBuffer.GetView()
		: CookedExportsDataBuffer.GetView().Mid(CookedExportsSize);

#if !WITH_OFFSET_TABLE
	// The loader finds the lookup table from the end of the last export, so nothing may follow the export data
	uint64 LastExportEnd = 0;
	for (const FPackageStorePackage::FExport& Export : Package->Exports)
	{
		LastExportEnd = FMath::Max(LastExportEnd, Export.SerialOffset + Export.SerialSize);
	}
	for (const FPackageStorePackage::FCellExport& CellExport : Package->CellExports)
	{
		LastExportEnd = FMath::Max(LastExportEnd, CellExport.SerialOffset + CellExport.SerialSize);
	}
	checkf(LastExportEnd == CookedExportsSize,
		TEXT("Package '%s' has %llu bytes of cooked export data but the last export ends at %llu"),
		*Package->Name.ToString(), CookedExportsSize, LastExportEnd);
	const uint64 LookupTableSizePrefix = sizeof(int64);
#else
	const uint64 LookupTableSizePrefix = 0;
#endif

	const uint64 HeaderSize = Package->HeaderBuffer.DataSize();
	const uint64 ExportsEndOffset = HeaderSize + CookedExportsSize;
	const uint64 BulkDataLookupTableOffset = Align(ExportsEndOffset, sizeof(uint64));

	const int64 BulkDataLookupTableSize = Package->BulkDataLookupTable.Num() * sizeof(FZenBulkDataLookupTableEntry);
	const uint64 InlinePayloadsOffset = BulkDataLookupTableOffset + LookupTableSizePrefix + BulkDataLookupTableSize;
	const uint64 BundleBufferSize = InlinePayloadsOffset + InlinePayloads.GetSize();

	FIoBuffer BundleBuffer(BundleBufferSize);
	uint8* BundleData = BundleBuffer.Data();
	FMemory::Memcpy(BundleData, Package->HeaderBuffer.Data(), HeaderSize);
	FMemory::Memcpy(BundleData + HeaderSize, CookedExportsDataBuffer.Data(), CookedExportsSize);
	FMemory::Memzero(BundleData + ExportsEndOffset, BulkDataLookupTableOffset - ExportsEndOffset);

	FBufferWriter LookupTableArchive(BundleData + BulkDataLookupTableOffset, LookupTableSizePrefix + BulkDataLookupTableSize);
#if !WITH_OFFSET_TABLE
	int64 SerializedLookupTableSize = BulkDataLookupTableSize;
	LookupTableArchive << SerializedLookupTableSize;
#endif
	for (FZenBulkDataLookupTableEntry Entry : Package->BulkDataLookupTable)
	{
		if (FBulkData::HasFlags(static_cast<EBulkDataFlags>(Entry.Flags), BULKDATA_PayloadAtEndOfFile) == false)
		{
			// Packages cooked before the inline bulkdata section keep their payloads in the export data
			checkf(Entry.SerialOffset >= 0 && Entry.SerialSize >= 0 && uint64(Entry.SerialSize) <= InlinePayloads.GetSize()
				&& uint64(Entry.SerialOffset) <= InlinePayloads.GetSize() - uint64(Entry.SerialSize),
				TEXT("Package '%s' has inline bulkdata (offset %lld, size %lld) outside of its %llu bytes of inline payloads. Packages cooked before the inline bulkdata section must be recooked."),
				*Package->Name.ToString(), Entry.SerialOffset, Entry.SerialSize, InlinePayloads.GetSize());

			// Cooked inline payload offsets are relative to the start of the payloads, make them relative to the chunk
			Entry.SerialOffset += InlinePayloadsOffset;
		}
		LookupTableArchive << Entry;
	}
	check(LookupTableArchive.Tell() == int64(LookupTableSizePrefix) + BulkDataLookupTableSize);

	FMemory::Memcpy(BundleData + InlinePayloadsOffset, InlinePayloads.GetData(), InlinePayloads.GetSize());

#if WITH_OFFSET_TABLE
	if (BulkDataLookupTableSize > 0)
	{
		// The header was written with these rows still free, their offsets being known only here
		FPackageOffsetTableBuilder OffsetTable = Package->OffsetTable;
		OffsetTable.AddSpan(FZenPackageHeader::GetRowFourCc(EZenPackageRow::BulkDataLookupTable),
			{ .Offset = int64(BulkDataLookupTableOffset), .Size = BulkDataLookupTableSize });
		if (HasInlineBulkData(Package))
		{
			OffsetTable.AddSpan(FZenPackageHeader::GetRowFourCc(EZenPackageRow::InlineBulkData),
				{ .Offset = int64(InlinePayloadsOffset), .Size = int64(InlinePayloads.GetSize()) });
		}
		FBufferWriter HeaderArchive(BundleData, HeaderSize);
		HeaderArchive.Seek(sizeof(FZenPackageSummary));
		OffsetTable.WritePrimary(HeaderArchive);
	}
	RebaseOffsetTableOverflow(Package, BundleBuffer);
#endif

	return BundleBuffer;
}

void FPackageStoreOptimizer::FindScriptObjectsRecursive(
	TMap<FPackageObjectIndex, FScriptObjectData>& OutScriptObjectsMap, FPackageObjectIndex OuterIndex, UObject* Object)
{
	if (!Object->HasAllFlags(RF_Public))
	{
		UE_LOGF(LogPackageStoreOptimizer, Verbose, "Skipping script object: %ls (!RF_Public)", *Object->GetFullName());
		return;
	}

	FString OuterFullName;
	FPackageObjectIndex OuterCDOClassIndex;
	{
		const FScriptObjectData* Outer = OutScriptObjectsMap.Find(OuterIndex);
		check(Outer);
		OuterFullName = Outer->FullName;
		OuterCDOClassIndex = Outer->CDOClassIndex;
	}

	FName ObjectName = Object->GetFName();

	FString TempFullName = OuterFullName;
	TempFullName.AppendChar(TEXT('/'));
	ObjectName.AppendString(TempFullName);

	TempFullName.ToLowerInline();
	FPackageObjectIndex GlobalImportIndex = FPackageObjectIndex::FromScriptPath(TempFullName);

	FScriptObjectData* ScriptImport = OutScriptObjectsMap.Find(GlobalImportIndex);
	if (ScriptImport)
	{
		UE_LOGF(LogPackageStoreOptimizer, Fatal, "Import name hash collision \"%ls\" and \"%ls", *TempFullName, *ScriptImport->FullName);
	}

	FPackageObjectIndex CDOClassIndex = OuterCDOClassIndex;
	if (CDOClassIndex.IsNull())
	{
		TCHAR NameBuffer[FName::StringBufferSize];
		uint32 Len = ObjectName.ToString(NameBuffer);
		if (FCString::Strncmp(NameBuffer, TEXT("Default__"), 9) == 0)
		{
			FString CDOClassFullName = OuterFullName;
			CDOClassFullName.AppendChar(TEXT('/'));
			CDOClassFullName.AppendChars(NameBuffer + 9, Len - 9);
			CDOClassFullName.ToLowerInline();

			CDOClassIndex = FPackageObjectIndex::FromScriptPath(CDOClassFullName);
		}
	}

	ScriptImport = &OutScriptObjectsMap.Add(GlobalImportIndex);
	ScriptImport->GlobalIndex = GlobalImportIndex;
	ScriptImport->FullName = MoveTemp(TempFullName);
	ScriptImport->OuterIndex = OuterIndex;
	ScriptImport->ObjectName = ObjectName;
	ScriptImport->CDOClassIndex = CDOClassIndex;

	TArray<UObject*> InnerObjects;
	GetObjectsWithOuter(Object, InnerObjects, EGetObjectsFlags::None);
	for (UObject* InnerObject : InnerObjects)
	{
		FindScriptObjectsRecursive(OutScriptObjectsMap, GlobalImportIndex, InnerObject);
	}
};

void FPackageStoreOptimizer::FindScriptObjects()
{
	FindScriptObjects(ScriptObjectsMap);
	TotalScriptObjectCount = ScriptObjectsMap.Num();

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	AutoRTFM::UnreachableIfClosed();
	if (Verse::VPackage* BuiltInPackage = Verse::GlobalProgram->LookupPackage("$BuiltIn"))
	{
		for (int32 Index = 0; Index < BuiltInPackage->NumDefinitions(); ++Index)
		{
			Verse::VUniqueString& VersePath = BuiltInPackage->GetDefinitionName(Index);
			FPackageObjectIndex GlobalImportIndex = FPackageObjectIndex::FromVersePath(VersePath.AsStringView());

			FScriptCellData* ScriptImport = ScriptCellsMap.Find(GlobalImportIndex);
			if (ScriptImport)
			{
				UE_LOGF(LogPackageStoreOptimizer, Fatal, "Import name hash collision \"%ls\" and \"%s\"", *VersePath.AsString(), *ScriptImport->VersePath);
			}

			ScriptImport = &ScriptCellsMap.Add(GlobalImportIndex);
			ScriptImport->GlobalIndex = GlobalImportIndex;
			ScriptImport->VersePath = VersePath.AsStringView();
		}
	}
#endif
}

void FPackageStoreOptimizer::FindScriptObjects(TMap<FPackageObjectIndex, FScriptObjectData>& OutScriptObjectsMap)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FindScriptObjects);
	TArray<UPackage*> ScriptPackages;
	FindAllRuntimeScriptPackages(ScriptPackages);

	TArray<UObject*> InnerObjects;
	for (UPackage* Package : ScriptPackages)
	{
		FName ObjectName = Package->GetFName();
		FString FullName = Package->GetName();

		FullName.ToLowerInline();
		FPackageObjectIndex GlobalImportIndex = FPackageObjectIndex::FromScriptPath(FullName);

		FScriptObjectData* ScriptImport = OutScriptObjectsMap.Find(GlobalImportIndex);
		checkf(!ScriptImport, TEXT("Import name hash collision \"%s\" and \"%s"), *FullName, *ScriptImport->FullName);

		ScriptImport = &OutScriptObjectsMap.Add(GlobalImportIndex);
		ScriptImport->GlobalIndex = GlobalImportIndex;
		ScriptImport->FullName = FullName;
		ScriptImport->OuterIndex = FPackageObjectIndex();
		ScriptImport->ObjectName = ObjectName;

		InnerObjects.Reset();
		GetObjectsWithOuter(Package, InnerObjects, EGetObjectsFlags::None);
		for (UObject* InnerObject : InnerObjects)
		{
			FindScriptObjectsRecursive(OutScriptObjectsMap, GlobalImportIndex, InnerObject);
		}
	}

	// Moved script objects that cook under their old path, see CookedScriptPathAliases.h
	for (FName AliasedPackageName : UE::CookedScriptPathAliases::GetAliasedPackages())
	{
		UPackage* AliasedPackage = FindObjectFast<UPackage>(nullptr, AliasedPackageName);
		if (!AliasedPackage)
		{
			continue;
		}

		InnerObjects.Reset();
		GetObjectsWithOuter(AliasedPackage, InnerObjects, EGetObjectsFlags::None);
		for (UObject* Object : InnerObjects)
		{
			FName CookedPackageName;
			FName CookedObjectName;
			if (!Object->HasAllFlags(RF_Public) ||
				!UE::CookedScriptPathAliases::FindCookedPath(AliasedPackageName, Object->GetFName(), CookedPackageName, CookedObjectName))
			{
				continue;
			}

			FString OuterFullName = CookedPackageName.ToString();
			OuterFullName.ToLowerInline();
			const FPackageObjectIndex OuterIndex = FPackageObjectIndex::FromScriptPath(OuterFullName);
			if (!OutScriptObjectsMap.Contains(OuterIndex))
			{
				UE_LOGF(LogPackageStoreOptimizer, Warning, "Skipping cooked alias of %ls: package %ls is not a script package", *Object->GetPathName(), *OuterFullName);
				continue;
			}

			FString FullName = OuterFullName / CookedObjectName.ToString();
			FullName.ToLowerInline();
			const FPackageObjectIndex GlobalImportIndex = FPackageObjectIndex::FromScriptPath(FullName);
			if (const FScriptObjectData* Existing = OutScriptObjectsMap.Find(GlobalImportIndex))
			{
				UE_LOGF(LogPackageStoreOptimizer, Fatal, "Import name hash collision \"%ls\" and \"%ls\"", *FullName, *Existing->FullName);
			}

			FPackageObjectIndex CDOClassIndex;
			const FString CookedObjectString = CookedObjectName.ToString();
			if (CookedObjectString.StartsWith(TEXT("Default__"), ESearchCase::CaseSensitive))
			{
				FString CDOClassFullName = OuterFullName / CookedObjectString.RightChop(9);
				CDOClassFullName.ToLowerInline();
				CDOClassIndex = FPackageObjectIndex::FromScriptPath(CDOClassFullName);
			}

			FScriptObjectData& ScriptImport = OutScriptObjectsMap.Add(GlobalImportIndex);
			ScriptImport.GlobalIndex = GlobalImportIndex;
			ScriptImport.FullName = FullName;
			ScriptImport.OuterIndex = OuterIndex;
			ScriptImport.ObjectName = CookedObjectName;
			ScriptImport.CDOClassIndex = CDOClassIndex;

			TArray<UObject*> AliasInnerObjects;
			GetObjectsWithOuter(Object, AliasInnerObjects, EGetObjectsFlags::None);
			for (UObject* InnerObject : AliasInnerObjects)
			{
				FindScriptObjectsRecursive(OutScriptObjectsMap, GlobalImportIndex, InnerObject);
			}
		}
	}
}

FIoBuffer FPackageStoreOptimizer::CreateScriptObjectsBuffer() const
{
	TArray<FScriptObjectData> ScriptObjectsAsArray;
	ScriptObjectsMap.GenerateValueArray(ScriptObjectsAsArray);
	Algo::Sort(ScriptObjectsAsArray, [](const FScriptObjectData& A, const FScriptObjectData& B)
	{
		return A.FullName < B.FullName;
	});
	
	TArray<FScriptObjectEntry> ScriptObjectEntries;
	ScriptObjectEntries.Reserve(ScriptObjectsAsArray.Num());
	FPackageStoreNameMapBuilder NameMapBuilder;
	NameMapBuilder.SetNameMapType(FMappedName::EType::Global);
	for (const FScriptObjectData& ImportData : ScriptObjectsAsArray)
	{
		NameMapBuilder.MarkNameAsReferenced(ImportData.ObjectName);
		FScriptObjectEntry& Entry = ScriptObjectEntries.AddDefaulted_GetRef();
		Entry.Mapped = NameMapBuilder.MapName(ImportData.ObjectName);
		Entry.GlobalIndex = ImportData.GlobalIndex;
		Entry.OuterIndex = ImportData.OuterIndex;
		Entry.CDOClassIndex = ImportData.CDOClassIndex;
	}

	FLargeMemoryWriter ScriptObjectsArchive(0, true);
	SaveNameBatch(NameMapBuilder.GetNameMap(), ScriptObjectsArchive);
	int32 NumScriptObjects = ScriptObjectEntries.Num();
	ScriptObjectsArchive << NumScriptObjects;
	for (FScriptObjectEntry& Entry : ScriptObjectEntries)
	{
		ScriptObjectsArchive << Entry;
	}

	int64 DataSize = ScriptObjectsArchive.TotalSize();
	return FIoBuffer(FIoBuffer::AssumeOwnership, ScriptObjectsArchive.ReleaseOwnership(), DataSize);
}

void FPackageStoreOptimizer::LoadScriptObjectsBuffer(const FIoBuffer& ScriptObjectsBuffer)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(LoadScriptObjectsBuffer);
	FLargeMemoryReader ScriptObjectsArchive(ScriptObjectsBuffer.Data(), ScriptObjectsBuffer.DataSize());
	TArray<FDisplayNameEntryId> NameMap = LoadNameBatch(ScriptObjectsArchive);
	int32 NumScriptObjects;
	ScriptObjectsArchive << NumScriptObjects;
	for (int32 Index = 0; Index < NumScriptObjects; ++Index)
	{
		FScriptObjectEntry Entry{};
		ScriptObjectsArchive << Entry;
		FScriptObjectData& ImportData = ScriptObjectsMap.Add(Entry.GlobalIndex);
		FMappedName MappedName = Entry.Mapped;
		ImportData.ObjectName = NameMap[MappedName.GetIndex()].ToName(MappedName.GetNumber());
		ImportData.GlobalIndex = Entry.GlobalIndex;
		ImportData.OuterIndex = Entry.OuterIndex;
		ImportData.CDOClassIndex = Entry.CDOClassIndex;
	}
}

FPackageStoreEntryResource FPackageStoreOptimizer::CreatePackageStoreEntry(const FPackageStorePackage* Package, const FPackageStorePackage* OptionalSegmentPackage) const
{
	FPackageStoreEntryResource Result;
	Result.Flags = EPackageStoreEntryFlags::HasPackageData;

	if (OptionalSegmentPackage)
	{
		Result.Flags |= EPackageStoreEntryFlags::OptionalSegment;
		if (OptionalSegmentPackage->HasEditorData())
		{
			// AutoOptional packages are saved with editor data included
			Result.Flags |= EPackageStoreEntryFlags::AutoOptional;
		}
	}

	if (Package->PackageFlags & PKG_LoadUncooked)
	{
		Result.Flags |= EPackageStoreEntryFlags::LoadUncooked;
	}
	
	Result.PackageName = Package->Name;
	Result.PackageId = FPackageId::FromName(Package->Name);
	Result.ImportedPackageIds.Reserve(Package->ImportedPackages.Num());
	for (const FPackageStorePackage::FImportedPackageRef& ImportedPackage : Package->ImportedPackages)
	{
		Result.ImportedPackageIds.Add(ImportedPackage.Id);
	}
	
	if (OptionalSegmentPackage)
	{
		Result.OptionalSegmentImportedPackageIds.Reserve(OptionalSegmentPackage->ImportedPackages.Num());
		for (const FPackageStorePackage::FImportedPackageRef& ImportedPackage : OptionalSegmentPackage->ImportedPackages)
		{
			Result.OptionalSegmentImportedPackageIds.Add(ImportedPackage.Id);
		}
	}

	Result.SoftPackageReferences.Reserve(Package->SoftPackageReferences.Num());
	for (const FName& SoftRefName : Package->SoftPackageReferences)
	{
		TCHAR NameStr[FName::StringBufferSize];
		const uint32 NameLen = SoftRefName.ToString(NameStr);
		const FStringView SoftRef(NameStr, NameLen);

		if (!FPackageName::IsScriptPackage(SoftRef))
		{
			// Text only check because the legacy stage runs without the cooked plugin mount points registered.
			if (!FPackageName::IsValidTextForLongPackageName(SoftRef))
			{
				UE_LOGF(LogPackageStoreOptimizer, Display, "Skipping invalid soft package reference name '%ls'", *SoftRefName.ToString());
				continue;
			}

			Result.SoftPackageReferences.Add(FPackageId::FromName(SoftRefName));
		}
	}
	Result.SoftPackageReferences.Sort();

	return Result;
}

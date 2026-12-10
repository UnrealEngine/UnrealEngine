// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnDiskOverrides.h"

#include "Algo/Reverse.h"
#include "Containers/Array.h"
#include "HAL/FileManager.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Guid.h"
#include "Misc/StringBuilder.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/JsonWriter.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectResource.h"
#include "UObject/ObjectVersion.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/PropertyTypeName.h"
#include "UObject/UnrealNames.h"

namespace UE::AssetStringify
{
	const TCHAR* const OnDiskOverridesKey = TEXT("__OverriddenPropertiesOnDisk");

	// Mirrors the part of AssetRegistry's FPackageReader the decoder needs. FPackageReader stays the source
	// of truth. The offset table and custom-version compatibility checks are left out.
	class FOnDiskPackageReader : public FArchiveUObject
	{
	public:
		FOnDiskPackageReader()
		{
			SetIsLoading(true);
			SetIsPersistent(true);
		}

		bool OpenPackageFile(const FString& InPackageFilename)
		{
			PackageFilename = InPackageFilename;
			Loader.Reset(IFileManager::Get().CreateFileReader(*PackageFilename));
			if (!Loader)
			{
				return false;
			}
			*this << PackageFileSummary;
			if (PackageFileSummary.Tag != PACKAGE_FILE_TAG || IsError())
			{
				return false;
			}
			SetUEVer(PackageFileSummary.GetFileVersionUE());
			SetLicenseeUEVer(PackageFileSummary.GetFileVersionLicenseeUE());
			SetEngineVer(PackageFileSummary.SavedByEngineVersion);
			SetCustomVersions(PackageFileSummary.GetCustomVersionContainer());
			SetUseUnversionedPropertySerialization((PackageFileSummary.GetPackageFlags() & PKG_UnversionedProperties) != 0);
			PackageFileSize = Loader->TotalSize();
			return true;
		}

		const FPackageFileSummary& GetPackageFileSummary() const
		{
			return PackageFileSummary;
		}

		bool GetImports(TArray<FObjectImport>& OutImportMap)
		{
			return SerializeNameMap()
				&& SerializeTable(PackageFileSummary.ImportOffset, PackageFileSummary.ImportCount, OutImportMap);
		}

		bool GetExports(TArray<FObjectExport>& OutExportMap)
		{
			return SerializeNameMap()
				&& SerializeTable(PackageFileSummary.ExportOffset, PackageFileSummary.ExportCount, OutExportMap);
		}

		virtual FString GetArchiveName() const override
		{
			return PackageFilename;
		}

		virtual void Serialize(void* Data, int64 Length) override
		{
			Loader->Serialize(Data, Length);
			if (Loader->IsError())
			{
				SetError();
			}
		}

		virtual void Seek(int64 InPos) override
		{
			Loader->Seek(InPos);
			if (Loader->IsError())
			{
				SetError();
			}
		}

		virtual int64 Tell() override
		{
			return Loader->Tell();
		}

		virtual int64 TotalSize() override
		{
			return Loader->TotalSize();
		}

		virtual FArchive& operator<<(FName& Name) override
		{
			int32 NameIndex = 0;
			FArchive& Ar = *this;
			Ar << NameIndex;
			if (!NameMap.IsValidIndex(NameIndex))
			{
				SetError();
				return *this;
			}
			int32 Number = 0;
			Ar << Number;
			Name = NameMap[NameIndex] == NAME_None ? FName() : FName(NameMap[NameIndex], Number);
			return *this;
		}

	private:
		bool StartSerializeSection(int64 Offset)
		{
			// Byte 0 holds the summary, so no table can start there.
			if (Offset <= 0 || PackageFileSize < Offset)
			{
				return false;
			}
			ClearError();
			Loader->ClearError();
			Seek(Offset);
			return !IsError();
		}

		bool SerializeNameMap()
		{
			if (NameMap.Num() > 0 || PackageFileSummary.NameCount <= 0)
			{
				return true;
			}
			if (!StartSerializeSection(PackageFileSummary.NameOffset)
				|| PackageFileSize < Tell() + PackageFileSummary.NameCount)
			{
				return false;
			}
			for (int32 NameMapIndex = 0; NameMapIndex < PackageFileSummary.NameCount; ++NameMapIndex)
			{
				FNameEntrySerialized NameEntry(ENAME_LinkerConstructor);
				*this << NameEntry;
				if (IsError())
				{
					NameMap.Reset();
					return false;
				}
				NameMap.Add(FName(NameEntry));
			}
			return true;
		}

		template <typename EntryType>
		bool SerializeTable(int64 Offset, int32 Count, TArray<EntryType>& OutTable)
		{
			OutTable.Reset();
			if (Count <= 0)
			{
				return true;
			}
			if (!StartSerializeSection(Offset) || PackageFileSize < Tell() + Count)
			{
				return false;
			}
			OutTable.Reserve(Count);
			for (int32 EntryIndex = 0; EntryIndex < Count; ++EntryIndex)
			{
				*this << OutTable.Emplace_GetRef();
				if (IsError())
				{
					OutTable.Reset();
					return false;
				}
			}
			return true;
		}

		FString PackageFilename;
		TUniquePtr<FArchive> Loader;
		FPackageFileSummary PackageFileSummary;
		TArray<FName> NameMap;
		int64 PackageFileSize = 0;
	};

	// Mirrors EClassSerializationControlExtension::OverridableSerializationInformation, file-private in
	// Class.cpp, which stays the source of truth. UStruct::SerializeVersionedTaggedProperties writes that
	// enum as a byte at the head of every UClass tagged-property stream.
	static constexpr uint8 OverridableSerializationInformationFlag = 0x02;

	// Mirrors EPropertyTagFlags, file-private in PropertyTag.cpp, which stays the source of truth. These
	// bits decide which optional tag members follow.
	enum class EOnDiskPropertyTagFlags : uint8
	{
		None						= 0x00,
		HasArrayIndex				= 0x01,
		HasPropertyGuid				= 0x02,
		HasPropertyExtensions		= 0x04,
		HasBinaryOrNativeSerialize	= 0x08,
		BoolTrue					= 0x10,
		SkippedSerialize			= 0x20,
	};
	ENUM_CLASS_FLAGS(EOnDiskPropertyTagFlags);

	// Mirrors EPropertyTagExtension, file-private in PropertyTag.cpp, which stays the source of truth.
	enum class EOnDiskPropertyTagExtension : uint8
	{
		NoExtension				= 0x00,
		ReserveForFutureUse		= 0x01,
		OverridableInformation	= 0x02,
		HasExternalsObjects		= 0x04,
	};
	ENUM_CLASS_FLAGS(EOnDiskPropertyTagExtension);

	// The subset of FPropertyTag the walker reads, mirrored from the binary loading path of
	// operator<<(FStructuredArchive::FSlot, FPropertyTag&), which stays the source of truth. FPropertyTag's
	// default constructor and operator<< are not COREUOBJECT_API, so it cannot be used here.
	struct FOnDiskPropertyTag
	{
		FName Name;
		UE::FPropertyTypeName TypeName;
		int32 Size = 0;
		int32 ArrayIndex = 0;
		EOnDiskPropertyTagFlags Flags = EOnDiskPropertyTagFlags::None;
		EOverriddenPropertyOperation OverrideOperation = EOverriddenPropertyOperation::None;
		bool bExperimentalOverridableLogic = false;
		bool bExperimentalExternalObjects = false;
	};

	// Reads one tag header. A tag named None ends the stream. Returns false only on an archive error, which
	// the caller handles.
	static bool ReadOnDiskPropertyTag(FOnDiskPackageReader& Reader, FOnDiskPropertyTag& OutTag)
	{
		OutTag = FOnDiskPropertyTag();
		Reader << OutTag.Name;
		if (Reader.IsError() || OutTag.Name.IsNone())
		{
			return !Reader.IsError();
		}
		Reader << OutTag.TypeName;
		Reader << OutTag.Size;
		Reader << OutTag.Flags;
		if (EnumHasAnyFlags(OutTag.Flags, EOnDiskPropertyTagFlags::HasArrayIndex))
		{
			Reader << OutTag.ArrayIndex;
		}
		if (EnumHasAnyFlags(OutTag.Flags, EOnDiskPropertyTagFlags::HasPropertyGuid))
		{
			FGuid PropertyGuid;
			Reader << PropertyGuid;
		}
		if (EnumHasAnyFlags(OutTag.Flags, EOnDiskPropertyTagFlags::HasPropertyExtensions))
		{
			EOnDiskPropertyTagExtension Extensions = EOnDiskPropertyTagExtension::NoExtension;
			Reader << Extensions;
			if (EnumHasAnyFlags(Extensions, EOnDiskPropertyTagExtension::OverridableInformation))
			{
				Reader << OutTag.OverrideOperation;
				Reader << OutTag.bExperimentalOverridableLogic;
			}
			if (EnumHasAnyFlags(Extensions, EOnDiskPropertyTagExtension::HasExternalsObjects))
			{
				Reader << OutTag.bExperimentalExternalObjects;
			}
		}
		return !Reader.IsError();
	}

	// One FPackageIndex from an override sub-array. Path is empty when the import and export tables cannot
	// resolve it.
	struct FOnDiskOverrideRef
	{
		FString Ref;
		FString Path;
	};

	// How an overridable-logic container wrote its contents. None means no sub-arrays were written, and
	// Undecoded means the layout was not read or the decode was discarded.
	enum class EOnDiskOverrideMode : uint8
	{
		None,
		Replaced,
		Delta,
		ExternalObjects,
		Undecoded,
	};

	static const TCHAR* LexToString(EOnDiskOverrideMode Mode)
	{
		switch (Mode)
		{
		case EOnDiskOverrideMode::Replaced:			return TEXT("Replaced");
		case EOnDiskOverrideMode::Delta:			return TEXT("Delta");
		case EOnDiskOverrideMode::ExternalObjects:	return TEXT("ExternalObjects");
		case EOnDiskOverrideMode::Undecoded:		return TEXT("Undecoded");
		default:									return TEXT("None");
		}
	}

	// One overridable property in an export's tagged-property stream.
	struct FOnDiskOverrideProperty
	{
		FString Name;
		FString Type;
		FString Operation;
		EOnDiskOverrideMode Mode = EOnDiskOverrideMode::None;
		int32 ArrayIndex = 0;
		bool bExperimentalOverridableLogic = false;
		bool bExperimentalExternalObjects = false;
		TArray<FOnDiskOverrideRef> Replaced;
		TArray<FOnDiskOverrideRef> Removed;
		TArray<FOnDiskOverrideRef> Modified;
		TArray<FOnDiskOverrideRef> Shadowed;
		TArray<FOnDiskOverrideRef> Added;
	};

	struct FOnDiskOverrideExport
	{
		FString Object;
		int32 ExportIndex = INDEX_NONE;
		FString ObjectOperation;
		TArray<FOnDiskOverrideProperty> Properties;
	};

	static FString PropertyTypeToString(const UE::FPropertyTypeName& TypeName)
	{
		TStringBuilder<128> Builder;
		Builder << TypeName;
		return FString(Builder);
	}

	// Resolves a linker index to an object path through the import and export tables. Returns an empty
	// string for a null or out-of-range index or a looping outer chain. Delimiters match
	// UObject::GetPathName.
	static FString ResolveLinkerIndexToPath(FPackageIndex Index, const TArray<FObjectImport>& Imports,
		const TArray<FObjectExport>& Exports, const FString& LongPackageName)
	{
		if (Index.IsNull())
		{
			return FString();
		}

		TArray<FName, TInlineAllocator<8>> PathElements;
		const int32 MaxChainLength = Imports.Num() + Exports.Num();
		FPackageIndex Current = Index;
		while (!Current.IsNull())
		{
			// A chain longer than both tables combined must loop.
			if (PathElements.Num() > MaxChainLength)
			{
				return FString();
			}
			const FObjectResource* Resource = nullptr;
			if (Current.IsImport())
			{
				if (!Imports.IsValidIndex(Current.ToImport()))
				{
					return FString();
				}
				Resource = &Imports[Current.ToImport()];
			}
			else
			{
				if (!Exports.IsValidIndex(Current.ToExport()))
				{
					return FString();
				}
				Resource = &Exports[Current.ToExport()];
			}
			PathElements.Add(Resource->ObjectName);
			Current = Resource->OuterIndex;
		}

		// The package has no export entry, so export chains need its name added.
		if (Index.IsExport())
		{
			PathElements.Add(FName(*LongPackageName));
		}
		Algo::Reverse(PathElements);

		TStringBuilder<256> Path;
		for (int32 ElementIndex = 0; ElementIndex < PathElements.Num(); ++ElementIndex)
		{
			if (ElementIndex == 1)
			{
				Path << TEXT('.');
			}
			else if (ElementIndex == 2)
			{
				Path << SUBOBJECT_DELIMITER_CHAR;
			}
			else if (ElementIndex > 2)
			{
				Path << TEXT('.');
			}
			Path << PathElements[ElementIndex];
		}
		return FString(Path);
	}

	// Decoder state for one package file. bAborted is set only when the archive is unusable for every
	// remaining export.
	struct FOnDiskOverrideWalk
	{
		FOnDiskPackageReader& Reader;
		const TArray<FObjectImport>& Imports;
		const TArray<FObjectExport>& Exports;
		const FString& LongPackageName;
		FPackageFileVersion FileVersionUE;
		TArray<FOnDiskOverrideExport> ExportRecords;
		TArray<FString> Diagnostics;
		bool bAborted = false;

		void WalkExport(int32 ExportIndex);

	private:
		// Reads Count FPackageIndex entries. ValueEnd bounds the read so a bad count cannot run past the value.
		bool ReadEntries(int32 Count, int64 ValueEnd, TArray<FOnDiskOverrideRef>& OutRefs);
		bool DecodeArrayOverrides(const FOnDiskPropertyTag& Tag, int64 ValueEnd, FOnDiskOverrideProperty& OutProperty);
		void HandleExportReadError(int32 ExportIndex, int64 ProbeOffset, const FString& What);
		bool TryRecoverAfterExportError(int64 ProbeOffset);
	};

	// Clears the reader after a failed export so the rest of the package can still be walked. A bad name
	// index only flags the reader, but a loader error is sticky and re-flags it, so a one-byte probe tells
	// the two apart.
	bool FOnDiskOverrideWalk::TryRecoverAfterExportError(int64 ProbeOffset)
	{
		if (Reader.IsCriticalError())
		{
			return false;
		}
		Reader.ClearError();
		Reader.Seek(ProbeOffset);
		uint8 Probe = 0;
		Reader << Probe;
		return !Reader.IsError();
	}

	// Names what went unread so a partial walk does not read as a clean result.
	void FOnDiskOverrideWalk::HandleExportReadError(int32 ExportIndex, int64 ProbeOffset, const FString& What)
	{
		Diagnostics.Add(FString::Printf(TEXT("Export %d: read error %s; this export was not fully examined."),
			ExportIndex, *What));
		if (TryRecoverAfterExportError(ProbeOffset))
		{
			return;
		}
		bAborted = true;
		if (ExportIndex + 1 < Exports.Num())
		{
			Diagnostics.Add(FString::Printf(
				TEXT("Archive unusable after export %d; exports %d through %d were not examined."),
				ExportIndex, ExportIndex + 1, Exports.Num() - 1));
		}
	}

	bool FOnDiskOverrideWalk::ReadEntries(int32 Count, int64 ValueEnd, TArray<FOnDiskOverrideRef>& OutRefs)
	{
		if (Count < 0 || (int64)Count * (int64)sizeof(int32) > ValueEnd - Reader.Tell())
		{
			return false;
		}
		OutRefs.Reserve(Count);
		for (int32 EntryIndex = 0; EntryIndex < Count; ++EntryIndex)
		{
			FPackageIndex Entry;
			Reader << Entry;
			if (Reader.IsError())
			{
				return false;
			}
			FOnDiskOverrideRef& Ref = OutRefs.AddDefaulted_GetRef();
			if (Entry.IsImport())
			{
				Ref.Ref = FString::Printf(TEXT("Import:%d"), Entry.ToImport());
			}
			else if (Entry.IsExport())
			{
				Ref.Ref = FString::Printf(TEXT("Export:%d"), Entry.ToExport());
			}
			else
			{
				Ref.Ref = TEXT("Null");
			}
			Ref.Path = ResolveLinkerIndexToPath(Entry, Imports, Exports, LongPackageName);
		}
		return true;
	}

	// Decodes the sub-arrays FArrayProperty::SerializeItem writes for an overridable-logic object array,
	// mirrored from its save branch. A leading INDEX_NONE starts the Removed/Modified/Shadowed/Added delta,
	// any other count is the full Replaced array.
	// Returns false unless the decode ends exactly on ValueEnd, which turns a format change into a
	// diagnostic instead of garbage.
	bool FOnDiskOverrideWalk::DecodeArrayOverrides(const FOnDiskPropertyTag& Tag, int64 ValueEnd,
		FOnDiskOverrideProperty& OutProperty)
	{
		int32 NumReplaced = 0;
		Reader << NumReplaced;
		if (Reader.IsError())
		{
			return false;
		}

		// External-objects mode comes from the tag, not the sentinel. A replace-mode external array writes a
		// zero count (PropertyArray.cpp), which would otherwise read as an empty Replaced array.
		if (Tag.bExperimentalExternalObjects)
		{
			OutProperty.Mode = EOnDiskOverrideMode::ExternalObjects;
		}
		else if (NumReplaced != INDEX_NONE)
		{
			OutProperty.Mode = EOnDiskOverrideMode::Replaced;
		}
		else
		{
			OutProperty.Mode = EOnDiskOverrideMode::Delta;
		}

		if (NumReplaced != INDEX_NONE)
		{
			if (!ReadEntries(NumReplaced, ValueEnd, OutProperty.Replaced))
			{
				return false;
			}
			return Reader.Tell() == ValueEnd;
		}

		int32 NumRemoved = 0;
		Reader << NumRemoved;
		if (Reader.IsError() || !ReadEntries(NumRemoved, ValueEnd, OutProperty.Removed))
		{
			return false;
		}
		int32 NumModified = 0;
		Reader << NumModified;
		if (Reader.IsError() || !ReadEntries(NumModified, ValueEnd, OutProperty.Modified))
		{
			return false;
		}
		if (FileVersionUE >= EUnrealEngineObjectUE5Version::OS_SUB_OBJECT_SHADOW_SERIALIZATION)
		{
			int32 NumShadowed = 0;
			Reader << NumShadowed;
			if (Reader.IsError() || !ReadEntries(NumShadowed, ValueEnd, OutProperty.Shadowed))
			{
				return false;
			}
		}
		int32 NumAdded = 0;
		Reader << NumAdded;
		if (Reader.IsError() || !ReadEntries(NumAdded, ValueEnd, OutProperty.Added))
		{
			return false;
		}
		return Reader.Tell() == ValueEnd;
	}

	void FOnDiskOverrideWalk::WalkExport(int32 ExportIndex)
	{
		const FObjectExport& Export = Exports[ExportIndex];
		const int64 StreamStart = Export.SerialOffset + Export.ScriptSerializationStartOffset;
		const int64 StreamEnd = Export.SerialOffset + Export.ScriptSerializationEndOffset;
		if (StreamEnd <= StreamStart)
		{
			// The object's Serialize never reached SerializeTaggedProperties.
			return;
		}
		// FArchiveFileReader asserts on an out-of-range Seek, so a bad range is rejected rather than clamped.
		const int64 FileSize = Reader.TotalSize();
		if (StreamStart < 0 || StreamEnd > FileSize)
		{
			Diagnostics.Add(FString::Printf(
				TEXT("Export %d: script range [%lld, %lld) is outside the %lld byte file; this export was not ")
				TEXT("examined."),
				ExportIndex, StreamStart, StreamEnd, FileSize));
			return;
		}

		Reader.Seek(StreamStart);

		uint8 SerializationControl = 0;
		Reader << SerializationControl;
		EOverriddenPropertyOperation ObjectOperation = EOverriddenPropertyOperation::None;
		if ((SerializationControl & OverridableSerializationInformationFlag) != 0)
		{
			Reader << ObjectOperation;
		}
		if (Reader.IsError())
		{
			HandleExportReadError(ExportIndex, StreamStart, TEXT("at the head of the script stream"));
			return;
		}

		FOnDiskOverrideExport Record;
		Record.ExportIndex = ExportIndex;
		Record.Object = ResolveLinkerIndexToPath(FPackageIndex::FromExport(ExportIndex), Imports, Exports, LongPackageName);
		Record.ObjectOperation = GetOverriddenOperationString(ObjectOperation);

		// A stream without its terminating None tag was misparsed. Paths that report their own stop clear this.
		bool bNeedsUnterminatedDiagnostic = true;
		while (Reader.Tell() < StreamEnd)
		{
			FOnDiskPropertyTag Tag;
			if (!ReadOnDiskPropertyTag(Reader, Tag))
			{
				HandleExportReadError(ExportIndex, StreamStart, TEXT("parsing a property tag"));
				bNeedsUnterminatedDiagnostic = false;
				break;
			}
			if (Tag.Name.IsNone())
			{
				bNeedsUnterminatedDiagnostic = false;
				break;
			}

			const int64 ValueStart = Reader.Tell();
			const int64 ValueEnd = ValueStart + Tag.Size;
			if (Tag.Size < 0 || ValueEnd > StreamEnd)
			{
				Diagnostics.Add(FString::Printf(
					TEXT("Export %d: property %s claims %d value bytes, which runs past its script range; the ")
					TEXT("rest of this export's stream was not examined."),
					ExportIndex, *Tag.Name.ToString(), Tag.Size));
				bNeedsUnterminatedDiagnostic = false;
				break;
			}

			if (Tag.OverrideOperation != EOverriddenPropertyOperation::None || Tag.bExperimentalOverridableLogic)
			{
				FOnDiskOverrideProperty Property;
				Property.Name = Tag.Name.ToString();
				Property.Type = PropertyTypeToString(Tag.TypeName);
				Property.Operation = GetOverriddenOperationString(Tag.OverrideOperation);
				Property.ArrayIndex = Tag.ArrayIndex;
				Property.bExperimentalOverridableLogic = Tag.bExperimentalOverridableLogic;
				Property.bExperimentalExternalObjects = Tag.bExperimentalExternalObjects;

				if (EnumHasAnyFlags(Tag.Flags, EOnDiskPropertyTagFlags::SkippedSerialize) && Tag.Size != 0)
				{
					Diagnostics.Add(FString::Printf(
						TEXT("Export %d: property %s is tagged Skipped yet claims %d value bytes."),
						ExportIndex, *Property.Name, Tag.Size));
				}

				// Other entry layouts are reported without decoding. Class properties also tag as
				// NAME_ObjectProperty and serialize the same way.
				const bool bIsObjectArray = Tag.TypeName.GetName() == NAME_ArrayProperty
					&& Tag.TypeName.GetParameterName(0) == NAME_ObjectProperty;
				if (Tag.bExperimentalOverridableLogic && !bIsObjectArray)
				{
					Property.Mode = EOnDiskOverrideMode::Undecoded;
					Diagnostics.Add(FString::Printf(
						TEXT("Export %d: property %s has overridable logic on unsupported type %s; not decoded."),
						ExportIndex, *Property.Name, *Property.Type));
				}
				else if (Tag.bExperimentalOverridableLogic && !DecodeArrayOverrides(Tag, ValueEnd, Property))
				{
					if (Reader.IsError())
					{
						HandleExportReadError(ExportIndex, StreamStart,
							FString::Printf(TEXT("decoding overrides for property %s"), *Property.Name));
						bNeedsUnterminatedDiagnostic = false;
						break;
					}
					Property.Replaced.Reset();
					Property.Removed.Reset();
					Property.Modified.Reset();
					Property.Shadowed.Reset();
					Property.Added.Reset();
					Property.Mode = EOnDiskOverrideMode::Undecoded;
					Diagnostics.Add(FString::Printf(
						TEXT("Export %d: override decode for property %s did not end on the tag's value boundary; ")
						TEXT("discarded. The on-disk layout may have changed."),
						ExportIndex, *Property.Name));
				}

				Record.Properties.Add(MoveTemp(Property));
			}

			// Tag Size skips any value layout the walker does not understand.
			Reader.Seek(ValueEnd);
		}

		if (bNeedsUnterminatedDiagnostic)
		{
			Diagnostics.Add(FString::Printf(
				TEXT("Export %d: script stream ended at %lld without a terminating tag."), ExportIndex, StreamEnd));
		}

		if (ObjectOperation != EOverriddenPropertyOperation::None || Record.Properties.Num() > 0)
		{
			ExportRecords.Add(MoveTemp(Record));
		}
	}

	// Stringify writes LF-only line breaks (JsonObjectGraph's TPrettyJsonPrintPolicySingleNewLine), so the
	// spliced block must too.
	struct FSingleNewLinePrettyJsonPrintPolicy : public TPrettyJsonPrintPolicy<UTF8CHAR>
	{
		static inline void WriteLineTerminator(FArchive* Stream)
		{
			TJsonPrintPolicy<UTF8CHAR>::WriteString(Stream, FStringView(TEXT("\n")));
		}
	};
	using FOnDiskOverridesJsonWriter = TJsonWriter<UTF8CHAR, FSingleNewLinePrettyJsonPrintPolicy>;

	static void WriteOverrideRefArray(FOnDiskOverridesJsonWriter& Writer, const TCHAR* FieldName,
		const TArray<FOnDiskOverrideRef>& Refs)
	{
		Writer.WriteArrayStart(FieldName);
		for (const FOnDiskOverrideRef& Ref : Refs)
		{
			Writer.WriteObjectStart();
			Writer.WriteValue(TEXT("Ref"), Ref.Ref);
			Writer.WriteValue(TEXT("Path"), Ref.Path);
			Writer.WriteObjectEnd();
		}
		Writer.WriteArrayEnd();
	}

	// Exports are written in export-table order, and properties in stream order, as pretty-printed JSON.
	FUtf8String BuildOnDiskOverridesJson(const FString& LongPackageName, const FString& PackageFilename)
	{
		FOnDiskPackageReader Reader;
		if (!Reader.OpenPackageFile(PackageFilename))
		{
			return FUtf8String();
		}
		const FPackageFileSummary& Summary = Reader.GetPackageFileSummary();
		const FPackageFileVersion FileVersionUE = Summary.GetFileVersionUE();

		TArray<FOnDiskOverrideExport> ExportRecords;
		TArray<FString> Diagnostics;
		// FPackageFileSummary serialization can stop early for these, leaving the flags and table counts zero.
		if (!Summary.IsFileVersionValid())
		{
			Diagnostics.Add(TEXT("Package was saved unversioned, which this program cannot read; the package ")
				TEXT("summary is incomplete."));
		}
		else if (Summary.IsFileVersionTooNew())
		{
			Diagnostics.Add(FString::Printf(
				TEXT("Package file version %d is newer than this program supports (%d); the package was not decoded."),
				FileVersionUE.ToValue(), GPackageFileUEVersion.ToValue()));
		}
		else if ((Summary.GetPackageFlags() & PKG_UnversionedProperties) != 0)
		{
			Diagnostics.Add(TEXT("Package uses unversioned property serialization (cooked); there is no tagged ")
				TEXT("property stream to decode."));
		}
		// Ascending version order, so each message names the first missing feature.
		else if (FileVersionUE < EUnrealEngineObjectUE5Version::SCRIPT_SERIALIZATION_OFFSET)
		{
			Diagnostics.Add(TEXT("Package file version predates SCRIPT_SERIALIZATION_OFFSET; per-export script ")
				TEXT("ranges are not on disk, so the streams cannot be located."));
		}
		else if (FileVersionUE < EUnrealEngineObjectUE5Version::PROPERTY_TAG_EXTENSION_AND_OVERRIDABLE_SERIALIZATION)
		{
			Diagnostics.Add(TEXT("Package file version predates PROPERTY_TAG_EXTENSION_AND_OVERRIDABLE_SERIALIZATION; ")
				TEXT("override records cannot be present."));
		}
		else if (FileVersionUE < EUnrealEngineObjectUE5Version::PROPERTY_TAG_COMPLETE_TYPE_NAME)
		{
			// The older tag layout is only readable through CoreUObject's LoadPropertyTagNoFullType, which this
			// program cannot link.
			Diagnostics.Add(TEXT("Package file version predates PROPERTY_TAG_COMPLETE_TYPE_NAME; the legacy ")
				TEXT("property tag layout is not decoded."));
		}
		else
		{
			TArray<FObjectImport> Imports;
			TArray<FObjectExport> Exports;
			if (!Reader.GetImports(Imports) || !Reader.GetExports(Exports))
			{
				Diagnostics.Add(TEXT("Could not read the package's import and export tables."));
			}
			else
			{
				FOnDiskOverrideWalk Walk{ Reader, Imports, Exports, LongPackageName, FileVersionUE };
				for (int32 ExportIndex = 0; ExportIndex < Exports.Num() && !Walk.bAborted; ++ExportIndex)
				{
					Walk.WalkExport(ExportIndex);
				}
				ExportRecords = MoveTemp(Walk.ExportRecords);
				Diagnostics = MoveTemp(Walk.Diagnostics);
			}
		}

		FUtf8String Out;
		// InitialIndent 1 places the block one level inside the outer braces InjectTopLevelJsonBlock splices it into.
		TSharedRef<FOnDiskOverridesJsonWriter> Writer =
			TJsonWriterFactory<UTF8CHAR, FSingleNewLinePrettyJsonPrintPolicy>::Create(&Out, /*InitialIndent*/ 1);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("PackageFile"), PackageFilename);
		Writer->WriteValue(TEXT("FileVersionUE"), (int64)FileVersionUE.ToValue());
		Writer->WriteArrayStart(TEXT("Exports"));
		for (const FOnDiskOverrideExport& Record : ExportRecords)
		{
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("Object"), Record.Object);
			Writer->WriteValue(TEXT("ExportIndex"), Record.ExportIndex);
			Writer->WriteValue(TEXT("ObjectOperation"), Record.ObjectOperation);
			Writer->WriteArrayStart(TEXT("Properties"));
			for (const FOnDiskOverrideProperty& Property : Record.Properties)
			{
				Writer->WriteObjectStart();
				Writer->WriteValue(TEXT("Name"), Property.Name);
				Writer->WriteValue(TEXT("Type"), Property.Type);
				Writer->WriteValue(TEXT("Operation"), Property.Operation);
				// Only static-array properties ever tag a non-zero index.
				if (Property.ArrayIndex != 0)
				{
					Writer->WriteValue(TEXT("ArrayIndex"), Property.ArrayIndex);
				}
				Writer->WriteValue(TEXT("ExperimentalOverridableLogic"), Property.bExperimentalOverridableLogic);
				Writer->WriteValue(TEXT("ExperimentalExternalObjects"), Property.bExperimentalExternalObjects);
				if (Property.Mode != EOnDiskOverrideMode::None)
				{
					Writer->WriteValue(TEXT("Mode"), LexToString(Property.Mode));
				}
				// Checks the array too, so a replace-mode ExternalObjects array still shows any entries it wrote.
				if (Property.Mode == EOnDiskOverrideMode::Replaced || Property.Replaced.Num() > 0)
				{
					WriteOverrideRefArray(*Writer, TEXT("Replaced"), Property.Replaced);
				}
				if (Property.Mode == EOnDiskOverrideMode::Delta
					|| Property.Mode == EOnDiskOverrideMode::ExternalObjects)
				{
					WriteOverrideRefArray(*Writer, TEXT("Removed"), Property.Removed);
					WriteOverrideRefArray(*Writer, TEXT("Modified"), Property.Modified);
					WriteOverrideRefArray(*Writer, TEXT("Shadowed"), Property.Shadowed);
					WriteOverrideRefArray(*Writer, TEXT("Added"), Property.Added);
				}
				Writer->WriteObjectEnd();
			}
			Writer->WriteArrayEnd();
			Writer->WriteObjectEnd();
		}
		Writer->WriteArrayEnd();
		Writer->WriteArrayStart(TEXT("Diagnostics"));
		for (const FString& Diagnostic : Diagnostics)
		{
			Writer->WriteValue(Diagnostic);
		}
		Writer->WriteArrayEnd();
		Writer->WriteObjectEnd();
		Writer->Close();
		return Out;
	}

	bool InjectTopLevelJsonBlock(FUtf8String& InOutDocumentJson, const TCHAR* FieldName, const FUtf8String& BlockJson)
	{
		if (BlockJson.IsEmpty())
		{
			return false;
		}
		int32 ClosingBraceIndex = INDEX_NONE;
		if (!InOutDocumentJson.FindLastChar(UTF8CHAR('}'), ClosingBraceIndex))
		{
			return false;
		}

		auto IsJsonWhitespace = [](UTF8CHAR Char)
		{
			return Char == UTF8CHAR(' ') || Char == UTF8CHAR('\t') || Char == UTF8CHAR('\r') || Char == UTF8CHAR('\n');
		};
		int32 LastContentIndex = ClosingBraceIndex - 1;
		while (LastContentIndex >= 0 && IsJsonWhitespace(InOutDocumentJson[LastContentIndex]))
		{
			--LastContentIndex;
		}
		if (LastContentIndex < 0)
		{
			return false;
		}

		// An empty top-level object takes no separating comma.
		FUtf8String Insertion;
		Insertion += InOutDocumentJson[LastContentIndex] == UTF8CHAR('{') ? UTF8TEXTVIEW("\n\t\"") : UTF8TEXTVIEW(",\n\t\"");
		Insertion.Append(FieldName, FCString::Strlen(FieldName));
		Insertion += UTF8TEXTVIEW("\": ");
		Insertion += BlockJson;
		if (LastContentIndex + 1 == ClosingBraceIndex)
		{
			Insertion += UTF8TEXTVIEW("\n");
		}
		InOutDocumentJson.InsertAt(LastContentIndex + 1, Insertion);
		return true;
	}
}

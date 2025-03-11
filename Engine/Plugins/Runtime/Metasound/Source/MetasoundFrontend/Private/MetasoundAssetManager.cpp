// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundAssetManager.h"
#include "MetasoundAssetReferenceTagCollection.h"
#include "MetasoundFrontendRegistryKey.h"


namespace Metasound::Frontend
{
	namespace AssetManagerPrivate
	{
		static TUniquePtr<IMetaSoundAssetManager> Instance;
	} // AssetManagerPrivate

	namespace AssetTags
	{
		// Deprecated Tag Identifiers
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const FString ArrayDelim = TEXT(",");

		const FName AssetClassID = "AssetClassID";

#if WITH_EDITORONLY_DATA
		const FName IsPreset = "bIsPreset";
#endif // WITH_EDITORONLY_DATA

		const FName RegistryVersionMajor = "RegistryVersionMajor";
		const FName RegistryVersionMinor = "RegistryVersionMinor";

#if WITH_EDITORONLY_DATA
		const FName RegistryInputTypes = "RegistryInputTypes";
		const FName RegistryOutputTypes = "RegistryOutputTypes";
#endif // WITH_EDITORONLY_DATA
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	} // namespace AssetTags

	namespace AssetTagsPrivate
	{
		static const FLazyName AssetClassID = "AssetClassID";
		static const FLazyName ClassVersion = "ClassVersion";

#if WITH_EDITORONLY_DATA
		static const FLazyName ClassReferences = "ClassReferences";
		static const FLazyName DisplayName = "DisplayName";
		static const FLazyName DocumentVersion = "DocumentVersion";
		static const FLazyName Inputs = "Inputs";
		static const FLazyName IsPreset = "bIsPreset";
		static const FLazyName Outputs = "Outputs";
		static const FLazyName DisplayInfo = "DisplayInfo";
#endif // WITH_EDITORONLY_DATA
	}

	FAssetClassQueryInfo::FAssetClassQueryInfo()
		: bIsValid(0)
	{
#if WITH_EDITORONLY_DATA
		bIsPreset = 0;
#endif // WITH_EDITORONLY_DATA
	}

	FAssetClassQueryInfo::FAssetClassQueryInfo(const IMetaSoundDocumentInterface& InDocInterface)
	{
		InitFromDocument(InDocInterface);
	}

	FAssetClassQueryInfo::FAssetClassQueryInfo(const FAssetData& InAssetData)
	{
		using namespace Frontend;

		if (InAssetData.IsAssetLoaded())
		{
			UObject* MetaSound = InAssetData.GetAsset();
			TScriptInterface<IMetaSoundDocumentInterface> DocInterface(MetaSound);

			check(DocInterface.GetObject());
			InitFromDocument(*DocInterface.GetInterface());
			return;
		}

		bool bSuccess = true;

#if WITH_EDITORONLY_DATA
		{
			FString DocVersionStr;
			bSuccess &= InAssetData.GetTagValue(AssetTagsPrivate::DocumentVersion, DocVersionStr);
			bSuccess &= FMetasoundFrontendVersionNumber::Parse(DocVersionStr, DocumentVersion);
		}

		{
			bool bTagIsPreset = false;
			bSuccess &= InAssetData.GetTagValue(AssetTagsPrivate::IsPreset, bTagIsPreset);
			bIsPreset = (uint8)bTagIsPreset;
		}

		{
			auto DeserializeTagFromJson = [&bSuccess, &InAssetData]<typename TStructType>(FName TagName, TStructType & OutStruct)
			{
				FString TagString;
				const bool bTagDataFound = InAssetData.GetTagValue(TagName, TagString);
				if (bTagDataFound)
				{
					return FJsonObjectConverter::JsonObjectStringToUStruct(TagString, &OutStruct);
				}
				return false;
			};


			{
				FMetaSoundAssetReferenceTagCollection ReferenceTagCollection;
				const bool bTagFound = DeserializeTagFromJson(AssetTagsPrivate::ClassReferences, ReferenceTagCollection);
				if (bTagFound)
				{
					ReferencedAssetKeys = MoveTemp(ReferenceTagCollection.AssetKeys);
				}
				else
				{
					bSuccess = false;
				}
			}

			bSuccess &= DeserializeTagFromJson(AssetTagsPrivate::DisplayInfo, DisplayInfo);
			bSuccess &= DeserializeTagFromJson(AssetTagsPrivate::Inputs, Inputs);
			bSuccess &= DeserializeTagFromJson(AssetTagsPrivate::Outputs, Outputs);
		}
#endif // WITH_EDITORONLY_DATA

		{
			FString ClassVersionStr;
			bSuccess &= InAssetData.GetTagValue(AssetTagsPrivate::ClassVersion, ClassVersionStr);
			bSuccess &= FMetasoundFrontendVersionNumber::Parse(ClassVersionStr, Version);
		}

		{
			FString AssetClassID;
			bSuccess &= InAssetData.GetTagValue(AssetTagsPrivate::AssetClassID, AssetClassID);
			ClassName = FMetasoundFrontendClassName(FName(), FName(*AssetClassID));
		}

		bIsValid = (int8)(bSuccess);
		AssetPath = FTopLevelAssetPath(InAssetData.PackageName, InAssetData.AssetName);
	}

	void FAssetClassQueryInfo::ExportToContext(FAssetRegistryTagsContext& OutContext) const
	{
		using FAssetRegistryTag = UObject::FAssetRegistryTag;

		OutContext.AddTag(FAssetRegistryTag(AssetTagsPrivate::AssetClassID, ClassName.Name.ToString(), FAssetRegistryTag::TT_Alphabetical));
		OutContext.AddTag(FAssetRegistryTag(AssetTagsPrivate::ClassVersion, Version.ToString(), FAssetRegistryTag::TT_Alphabetical));

#if WITH_EDITORONLY_DATA
		auto SerializeTagToJson = []<typename TStructType>(const TStructType & InStruct)
		{
			FString JsonString;
			FJsonObjectConverter::UStructToJsonObjectString(InStruct, JsonString);
			return JsonString;
		};

		OutContext.AddTag(FAssetRegistryTag(AssetTagsPrivate::DocumentVersion, DocumentVersion.ToString(), FAssetRegistryTag::TT_Alphabetical));
		OutContext.AddTag(FAssetRegistryTag(AssetTagsPrivate::IsPreset, FString(bIsPreset ? TEXT("1") : TEXT("0")), FAssetRegistryTag::TT_Numerical));

		const FMetaSoundAssetReferenceTagCollection AssetReferences{ ReferencedAssetKeys };
		OutContext.AddTag(FAssetRegistryTag(AssetTagsPrivate::ClassReferences, SerializeTagToJson(AssetReferences), FAssetRegistryTag::TT_Hidden));
		OutContext.AddTag(FAssetRegistryTag(AssetTagsPrivate::DisplayInfo, SerializeTagToJson(DisplayInfo), FAssetRegistryTag::TT_Hidden));
		OutContext.AddTag(FAssetRegistryTag(AssetTagsPrivate::Inputs, SerializeTagToJson(Inputs), FAssetRegistryTag::TT_Hidden));
		OutContext.AddTag(FAssetRegistryTag(AssetTagsPrivate::Outputs, SerializeTagToJson(Outputs), FAssetRegistryTag::TT_Hidden));
#endif // WITH_EDITORONLY_DATA
	}

	void FAssetClassQueryInfo::InitFromDocument(const IMetaSoundDocumentInterface& InDocInterface)
	{
		using namespace Frontend;

		const FMetasoundFrontendDocument& Document = InDocInterface.GetConstDocument();
		const FMetasoundFrontendClassMetadata& ClassMetadata = Document.RootGraph.Metadata;

		ClassName = Document.RootGraph.Metadata.GetClassName();
		Version = ClassMetadata.GetVersion();
		AssetPath = InDocInterface.GetAssetPathChecked();

#if WITH_EDITORONLY_DATA
		bIsPreset = (uint8)Document.RootGraph.PresetOptions.bIsPreset;
		DocumentVersion = Document.Metadata.Version.Number;

		DisplayInfo.ClassDescription = ClassMetadata.GetDescription();
		DisplayInfo.ClassDisplayName = ClassMetadata.GetDisplayName();
		DisplayInfo.Hierarchy = ClassMetadata.GetCategoryHierarchy();
		DisplayInfo.Keywords = ClassMetadata.GetKeywords();

		const FMetasoundFrontendGraphClass& GraphClass = Document.RootGraph;

		{
			IMetaSoundAssetManager& AssetManager = IMetaSoundAssetManager::GetChecked();
			auto IsAssetReference = [&AssetManager](const FMetasoundFrontendClass& Class)
			{
				return AssetManager.IsAssetClass(Class.Metadata);
			};
			
			auto GetAssetKey = [](const FMetasoundFrontendClass& Class)
			{
				return FMetaSoundAssetKey(Class.Metadata);
			};
			Algo::TransformIf(Document.Dependencies, ReferencedAssetKeys, IsAssetReference, GetAssetKey);
		}

		{
			auto CopyVertexInfo = [](const FMetasoundFrontendClassVertex& Vertex)
			{
				return FClassQueryVertexInfo
				{
					.Name = Vertex.Name,
					.TypeName = Vertex.TypeName,
					.AccessType = Vertex.AccessType
				};
			};
			Algo::Transform(GraphClass.Interface.Inputs, Inputs.ClassVertexInfo, CopyVertexInfo);
			Algo::Transform(GraphClass.Interface.Outputs, Outputs.ClassVertexInfo, CopyVertexInfo);
		}
#endif // WITH_EDITORONLY_DATA

		bIsValid = 1;
	}

	IMetaSoundAssetManager* IMetaSoundAssetManager::Get()
	{
		return AssetManagerPrivate::Instance.Get();
	}

	IMetaSoundAssetManager& IMetaSoundAssetManager::GetChecked()
	{
		check(AssetManagerPrivate::Instance.IsValid());
		return *AssetManagerPrivate::Instance;
	}

	void IMetaSoundAssetManager::Deinitialize()
	{
		if (AssetManagerPrivate::Instance.IsValid())
		{
			AssetManagerPrivate::Instance.Reset();
		}
	}

	void IMetaSoundAssetManager::Initialize(TUniquePtr<IMetaSoundAssetManager>&& InInterface)
	{
		check(!AssetManagerPrivate::Instance.IsValid());
		AssetManagerPrivate::Instance = MoveTemp(InInterface);
	}

	bool IMetaSoundAssetManager::IsTesting() const
	{
		return false;
	}
} // namespace Metasound::Frontend

FMetaSoundAssetKey::FMetaSoundAssetKey(const FMetasoundFrontendClassName& InClassName, const FMetasoundFrontendVersionNumber& InVersion)
	: ClassName(InClassName)
	, Version(InVersion)
{
}

FMetaSoundAssetKey::FMetaSoundAssetKey(const Metasound::Frontend::FNodeClassRegistryKey& RegKey)
{
	using namespace Metasound::Frontend;

	if (RegKey.Type != EMetasoundFrontendClassType::Invalid)
	{
		checkf(IsValidType(RegKey.Type), TEXT("Invalid ClassType '%s' for Registry Key"), LexToString(RegKey.Type));
		ClassName = RegKey.ClassName;
		Version = RegKey.Version;
	}
}

FMetaSoundAssetKey::FMetaSoundAssetKey(const FMetasoundFrontendClassMetadata& InMetadata)
{
	using namespace Metasound::Frontend;

	if (InMetadata.GetType() != EMetasoundFrontendClassType::Invalid)
	{
		checkf(IsValidType(InMetadata.GetType()), TEXT("Invalid ClassType '%s' for Registry Key"), LexToString(InMetadata.GetType()));
		ClassName = InMetadata.GetClassName();
		Version = InMetadata.GetVersion();
	}
}

const FMetaSoundAssetKey& FMetaSoundAssetKey::GetInvalid()
{
	static FMetaSoundAssetKey Invalid;
	return Invalid;
}

bool FMetaSoundAssetKey::IsValid() const
{
	return ClassName.IsValid() && Version.IsValid();
}

bool FMetaSoundAssetKey::IsValidType(EMetasoundFrontendClassType ClassType)
{
	switch (ClassType)
	{
		case EMetasoundFrontendClassType::External:
		case EMetasoundFrontendClassType::Graph:
			return true;

		case EMetasoundFrontendClassType::Input:
		case EMetasoundFrontendClassType::Literal:
		case EMetasoundFrontendClassType::Output:
		case EMetasoundFrontendClassType::Template:
		case EMetasoundFrontendClassType::Variable:
		case EMetasoundFrontendClassType::VariableDeferredAccessor:
		case EMetasoundFrontendClassType::VariableAccessor:
		case EMetasoundFrontendClassType::VariableMutator:
		case EMetasoundFrontendClassType::Invalid:
		default:
			break;
	}

	return false;
}

FString FMetaSoundAssetKey::ToString() const
{
	TStringBuilder<128> KeyStringBuilder;
	KeyStringBuilder.Append(ClassName.GetFullName().ToString());
	KeyStringBuilder.AppendChar('_');
	KeyStringBuilder.Append(FString::FromInt(Version.Major));
	KeyStringBuilder.AppendChar('.');
	KeyStringBuilder.Append(FString::FromInt(Version.Minor));
	return KeyStringBuilder.ToString();
}

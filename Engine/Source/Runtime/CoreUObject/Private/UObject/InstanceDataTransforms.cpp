// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/InstanceDataTransforms.h"
#if !UE_BUILD_SHIPPING_WITH_EDITOR && WITH_EDITORONLY_DATA 
#include "UObject/PropertyPathNameTree.h"
#include "UObject/PropertyStateTracking.h"
#include "UObject/InstanceDataObjectUtils.h"
#include "UObject/PropertyPathFunctions.h"
#include "UObject/UObjectThreadContext.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "Misc/StringOutputDevice.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/StrProperty.h"
#include "UObject/TextProperty.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/PropertyHelper.h"
#include "UObject/Package.h"
#include "Dom/JsonValue.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "HAL/FileManager.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "VerseVM/VVMNames.h"


DEFINE_LOG_CATEGORY_STATIC(LogInstanceDataTransforms, Display, Display);

// registers a method that can be looked up by a string name in FInstanceDataTransformRepository::RegisteredOperations
#define REGISTER_IDT_OPERATION(FunctionName) \
UE::Private::FRegesterInstanceDataTransformHelper _Registered##FunctionName{TEXT(#FunctionName), FunctionName}; \


namespace UE::Private
{
	enum EInstanceDataTransformResult
	{
		Break,
		Continue
	};

	typedef TSharedPtr<FJsonObject> FInstanceDataTransformParams;
	typedef TFunction<EInstanceDataTransformResult(TObjectPtr<UObject>& IDO, TObjectPtr<UObject>& Owner, const FPropertyPathName& BasePath, const FInstanceDataTransformParams&)> FInstanceDataTransformFunction;

	struct FInstanceDataTransform
	{
		FInstanceDataTransformParams Args;
		FInstanceDataTransformFunction Func;
	};

	class FInstanceDataTransformRepository
	{
	public:
		static FInstanceDataTransformRepository& Get()
		{
			static FInstanceDataTransformRepository Instance;
			return Instance;
		}

		const TArray<TSharedPtr<FInstanceDataTransform>>* FindTransforms(const FTopLevelAssetPath& ClassPath)
		{
			// the transform config for a class is found in <RootPackageDirectory>/Config/InstanceDataTransforms.json
			// TODO: I need to some research on wheather any work needs to be done in regards to making sure this file is treated properly by source control and the content worker.
			FPackagePath PackagePath = FPackagePath::FromPackageNameChecked(ClassPath.GetPackageName());
			if (PackagePath.IsMountedPath())
			{
				PackagePath.SetHeaderExtension(EPackageExtension::Asset); // silence missing extension warnings
				FString Directory = FPaths::GetPath(PackagePath.GetLocalFullPath());
				if (int32 Found = Directory.Find(TEXT("Content")); Found != INDEX_NONE)
				{
					Directory.LeftInline(Found);
				}
				Directory /= TEXT("Config");

				FString ConfigFilepath = Directory / TEXT("InstanceDataTransforms.json");
				if (IFileManager::Get().FileExists(*ConfigFilepath))
				{
					FDateTime FileModificationTime = IFileManager::Get().GetTimeStamp(*ConfigFilepath);

					if (FDateTime* LastReadTime = ConfigFileLastReadTime.Find(ConfigFilepath))
					{
						// check if the config file has been updated since the last time we read it
						if (*LastReadTime < FileModificationTime)
						{
							StructPathToIDTs.Empty(); // kill all cache
							ReadConfigFile(ConfigFilepath);
						}
					}
					else
					{
						ReadConfigFile(ConfigFilepath);
					}
				}
			}
			
			return StructPathToIDTs.Find(ClassPath);
		}

		const TArray<TSharedPtr<FInstanceDataTransform>>* FindTransforms(const TNotNull<UStruct*> Struct)
		{
			if(Struct->GetOuter() != Struct->GetPackage())
			{
				// can't support transforms for nested structs like 
				// anim blueprint's nested 'sparse class data':
				return nullptr;
			}
			return FindTransforms(Struct->GetStructPathName());
		}
	private:

		void ReadConfigFile(const FString& ConfigFilepath)
		{
			TSharedPtr<FJsonObject> ConfigJson;
			FString JsonRaw;
			if (FFileHelper::LoadFileToString(JsonRaw, *ConfigFilepath))
			{
				TSharedRef<TJsonReader<TCHAR>> JsonReader = TJsonReaderFactory<TCHAR>::Create(JsonRaw);
				if (FJsonSerializer::Deserialize(JsonReader, ConfigJson))
				{
					FString PackagePathString;
					if (!ConfigJson->TryGetStringField(TEXT("Package"), PackagePathString))
					{
						UE_LOG(LogInstanceDataTransforms, Warning, TEXT("'Package' feild was missing from '%s'"), *ConfigFilepath);
						return;
					}

					FPackagePath PackagePath;
					if (!FPackagePath::TryFromPackageName(PackagePathString, PackagePath))
					{
						UE_LOG(LogInstanceDataTransforms, Warning, TEXT("'ClassPackage' feild was malformed in '%s'"), *ConfigFilepath);
						return;
					}

					const TArray<TSharedPtr<FJsonValue>>* ClassTransformsJson = nullptr;
					if (!ConfigJson->TryGetArrayField(TEXT("ClassTransforms"), ClassTransformsJson) || !ClassTransformsJson)
					{
						UE_LOG(LogInstanceDataTransforms, Warning, TEXT("'ClassTransforms' array was missing or malformed in '%s'"), *ConfigFilepath);
						return;
					}

					for (const TSharedPtr<FJsonValue>& TransformInfoJson : *ClassTransformsJson)
					{
						TSharedPtr<FJsonObject>* TransformInfo;
						if (!TransformInfoJson->TryGetObject(TransformInfo) || !TransformInfo)
						{
							UE_LOG(LogInstanceDataTransforms, Warning, TEXT("Found a malfomed object in the 'ClassTransforms' array in '%s'"), *ConfigFilepath);
							continue;
						}

						FTopLevelAssetPath StructPath;
						if (FString ClassNameString; (*TransformInfo)->TryGetStringField(TEXT("Class"), ClassNameString))
						{
							FName ClassName = FName(ClassNameString);
							StructPath = FTopLevelAssetPath(PackagePath.GetPackageFName(), ClassName);
						}
						else if (FString StructNameString; (*TransformInfo)->TryGetStringField(TEXT("Struct"), StructNameString))
						{
							FName StructName = FName(StructNameString);
							StructPath = FTopLevelAssetPath(PackagePath.GetPackageFName(), StructName);
						}
						else
						{
							UE_LOG(LogInstanceDataTransforms, Warning, TEXT("an element of the 'ClassTransforms' array in '%s' was missing a 'Class' or 'Struct' field"), *ConfigFilepath);
							continue;
						}

						FString OpCode;
						if (!(*TransformInfo)->TryGetStringField(TEXT("OpCode"), OpCode))
						{
							UE_LOG(LogInstanceDataTransforms, Warning, TEXT("an element of the 'ClassTransforms' array in '%s' was missing a 'OpCode' field"), *ConfigFilepath);
							continue;
						}
						const FInstanceDataTransformFunction* Func = RegisteredOperations.Find(OpCode);
						if (!Func)
						{
							UE_LOG(LogInstanceDataTransforms, Warning, TEXT("The transform OpCode in '%s' was malformed. '%s' is not a valid operation."), *ConfigFilepath, *OpCode);
							continue;
						}
						FInstanceDataTransformParams Params;
						if (const FInstanceDataTransformParams* ParamsPtr; (*TransformInfo)->TryGetObjectField(TEXT("Params"), ParamsPtr))
						{
							Params = *ParamsPtr;
						}
						TArray<TSharedPtr<FInstanceDataTransform>>& ClassTransforms = StructPathToIDTs.FindOrAdd(StructPath);
						ClassTransforms.Add(MakeShared<FInstanceDataTransform>(Params, *Func));
					}
				}
			}
			ConfigFileLastReadTime.Add(ConfigFilepath, FDateTime::Now());
		}

		friend struct FRegesterInstanceDataTransformHelper;
		void RegisterOperation(FStringView Name, FInstanceDataTransformFunction Function)
		{
			RegisteredOperations.Add(FString(Name), Function);
		}

		TMap<FString, FDateTime> ConfigFileLastReadTime;
		TMap<FTopLevelAssetPath, TArray<TSharedPtr<FInstanceDataTransform>>> StructPathToIDTs;
		TMap<FString, FInstanceDataTransformFunction> RegisteredOperations;
	};

	struct FRegesterInstanceDataTransformHelper
	{
		FRegesterInstanceDataTransformHelper(FStringView Name, FInstanceDataTransformFunction Function)
		{
			FInstanceDataTransformRepository::Get().RegisterOperation(Name, Function);
		}
	};


	// TODO: this method allows dangerous and narrowing conversions. That's fine for now because the user explicitly asked to do so but in the future it could be good
	// to include a flag in the RedirectProperty params that specifies weather the user is ok with narrowing conversions
	bool TryCopyOrConvert(const FProperty* SourceProperty, const void* SourceContainer, int32 SourceIndex, FProperty* DestinationProperty, void* DestinationContainer, int32 DestinationIndex)
	{
		const void* SourceData = SourceProperty->ContainerPtrToValuePtr<void>(SourceContainer, SourceIndex == INDEX_NONE ? 0 : SourceIndex);
		void* DestinationData = DestinationProperty->ContainerPtrToValuePtr<void>(DestinationContainer, DestinationIndex == INDEX_NONE ? 0 : DestinationIndex);

		FUObjectSerializeContext* SerializeContext = FUObjectThreadContext::Get().GetSerializeContext();
		TGuardValue<bool> ScopedImpersonateProperties(SerializeContext->bImpersonateProperties, true);
		TArray<uint8> Buffer;
		FObjectWriter ObjectWriter(Buffer); // using FObjectWriter so that object properties will serialize correctly
		FStructuredArchiveFromArchive StructuredWriter(ObjectWriter);
		// todo: handle static arrays
		FPropertyTag WriteTag(const_cast<FProperty*>(SourceProperty), SourceIndex, (uint8*)SourceData);
		StructuredWriter.GetSlot() << WriteTag;
		WriteTag.SerializeTaggedProperty(StructuredWriter.GetSlot(), const_cast<FProperty*>(SourceProperty), (uint8*)SourceData, nullptr);

		FObjectReader ObjectReader(Buffer);
		FStructuredArchiveFromArchive StructuredReader(ObjectReader);

		FPropertyTag ReadTag;
		StructuredReader.GetSlot() << ReadTag;
		ReadTag.SetProperty(DestinationProperty);
		ReadTag.ArrayIndex = DestinationIndex;
		ReadTag.Name = DestinationProperty->GetFName();

		bool bResult = false;
		switch (DestinationProperty->ConvertFromType(ReadTag, StructuredReader.GetSlot(), (uint8*)DestinationContainer, SourceProperty->GetOwnerStruct(), nullptr))
		{
		case EConvertFromTypeResult::UseSerializeItem:
			if (SourceProperty->GetID() == DestinationProperty->GetID())
			{
				ReadTag.SerializeTaggedProperty(StructuredReader.GetSlot(), DestinationProperty, (uint8*)DestinationData, nullptr);
				bResult = true;
			}
			break;
		case EConvertFromTypeResult::Serialized:
			bResult = true;
			break;
		case EConvertFromTypeResult::CannotConvert:
			break;
		case EConvertFromTypeResult::Converted:
			bResult = true;
			break;
		}

		if (!bResult)
		{
			bool bTryTextSerialize = false;

			const auto IsStringType = [](const FProperty* Property)
				{
					static FName VerseStringName = "VerseStringProperty";
					return Property->IsA<FStrProperty>() || Property->IsA<FTextProperty>() || Property->IsA<FNameProperty>() || Property->GetID() == VerseStringName;
				};

			if (IsStringType(SourceProperty) || IsStringType(DestinationProperty))
			{
				// if either property is a string, text, or name, use text serialization
				bTryTextSerialize = true;
			}
			else if (const FStructProperty* SourceAsStructProperty = CastField<FStructProperty>(SourceProperty))
			{
				if (FStructProperty* DestinationAsStructProperty = CastField<FStructProperty>(DestinationProperty))
				{
					if (!SourceAsStructProperty->Struct->UseNativeSerialization() && !DestinationAsStructProperty->Struct->UseNativeSerialization())
					{
						// attempt to text serialize structs since ConvertFromType doesn't support them usually
						bTryTextSerialize = true;
					}
				}
			}

			// use ExportText_Direct and ImportText_Direct
			if (bTryTextSerialize)
			{
				FString StrBuffer;
				SourceProperty->ExportText_Direct(StrBuffer, SourceData, nullptr, nullptr, PPF_None);
				FStringOutputDevice ErrorOutput;
				DestinationProperty->ImportText_Direct(*StrBuffer, DestinationData, nullptr, PPF_None, &ErrorOutput);
				bResult = ErrorOutput.IsEmpty();
			}
		}

		return bResult;
	}

	bool TryCopyOrConvert(const FPropertyValueInContainer& SourceValue, const FPropertyValueInContainer& DestValue)
	{
		return TryCopyOrConvert(
			SourceValue.Property, SourceValue.Container, SourceValue.ArrayIndex,
			const_cast<FProperty*>(DestValue.Property), DestValue.Container, DestValue.ArrayIndex);
	}

	bool InferMisingTypeInfo(FPropertyTypeName& Type, UStruct*& CurrentStruct)
	{
		// fix structs that are missing their guids
		if (Type.GetName() == NAME_StructProperty && Type.GetParameterCount() == 1)
		{
			const UE::FPropertyTypeName& StructType = Type.GetParameter(0);
			if (StructType.GetParameterCount() == 1)
			{
				FName StructName = StructType.GetName();
				FName PackageName = StructType.GetParameter(0).GetName();
				FTopLevelAssetPath StructAssetPath(PackageName, StructName);
				if (UScriptStruct* Struct = Cast<UScriptStruct>(StaticFindObject(UStruct::StaticClass(), StructAssetPath)))
				{
					// recompile the type with the guid included
					FPropertyTypeNameBuilder Builder;
					Builder.AddName(NAME_StructProperty);
					Builder.BeginParameters();
					Builder.AddPath(Struct);
					Builder.AddGuid(Struct->GetCustomGuid());
					Builder.EndParameters();
					Type = Builder.Build();
					CurrentStruct = Struct;
					return true;
				}
			}
		}
		return false;
	}

	void InferMissingPathInfo(FPropertyPathName& Path, UStruct* CurrentStruct)
	{
		for (int32 SegmentIndex = 0; SegmentIndex < Path.GetSegmentCount(); ++SegmentIndex)
		{
			FPropertyPathNameSegment Segment = Path.GetSegment(SegmentIndex);
			bool bUpdateSegment = false;
			if (FPackageName::IsVersePackage(CurrentStruct->GetPackage()->GetName()))
			{
				FString PropertyName = Segment.Name.ToString();
				if (!PropertyName.StartsWith(TEXT("__verse_0x")))
				{
					PropertyName = Verse::Names::Private::MangleCasedName(PropertyName, PropertyName);
					Segment.Name = FName(PropertyName);
					bUpdateSegment = true;
				}
			}
			bUpdateSegment |= InferMisingTypeInfo(Segment.Type, CurrentStruct);

			if (bUpdateSegment)
			{
				Path.SetSegment(SegmentIndex, Segment);
			}
		}
	}

	void FlattenPropertyTree(const FPropertyPathNameTree& UnknownPropertyTree, TArray<FPropertyPathName>& OutPaths, FPropertyPathName& Path)
	{
		for (FPropertyPathNameTree::FConstIterator Itr = UnknownPropertyTree.CreateConstIterator(); Itr; ++Itr)
		{
			Path.Push(FPropertyPathNameSegment{ Itr.GetName(), Itr.GetType() });
			OutPaths.Push(Path);
			if (const FPropertyPathNameTree* SubTree = Itr.GetNode().GetSubTree())
			{
				FlattenPropertyTree(*SubTree, OutPaths, Path);
			}
			Path.Pop();
		}
	}

	void PatchStructs(TObjectPtr<UObject>& IDO, TObjectPtr<UObject>& Owner)
	{
		// search the unknown property tree for structs. If there are any, look up IDTs associated with that struct type and run them
		TSharedPtr<FPropertyPathNameTree> UnknownPropertyTree = FUnknownPropertyTree(Owner).FindOrCreate();

		// IDTs can modify the UnknownPropertyTree and iterating while modifying a tree is a no-no so pre-iterate and cache the paths that we want to visit ahead of time
		TArray<FPropertyPathName> Paths;
		FPropertyPathName BasePath;
		FlattenPropertyTree(*UnknownPropertyTree, Paths, BasePath);

		// search the unknown property tree for structs. If there are any, look up IDTs associated with that struct type and run them
		for (int32 i = 0; i < Paths.Num(); ++i)
		{
			FPropertyPathName& Path = Paths[i];
			FPropertyPathNameSegment LeafSegment = Path.GetSegment(Path.GetSegmentCount() - 1);

			auto PatchStruct = [&Path, &IDO, &Owner](const FPropertyTypeName& StructPath)
				{
					if (UStruct* Struct = UE::FindObjectByTypePath<UScriptStruct>(StructPath))
					{

						if (const TArray<TSharedPtr<Private::FInstanceDataTransform>>* IDTs = Private::FInstanceDataTransformRepository::Get().FindTransforms(Struct))
						{
							for (const TSharedPtr<Private::FInstanceDataTransform>& IDT : *IDTs)
							{
								Private::EInstanceDataTransformResult Result = IDT->Func(IDO, Owner, Path, IDT->Args);
								if (Result == Private::EInstanceDataTransformResult::Break)
								{
									break;
								}
							}
						}
					}
				};

			if (LeafSegment.Type.GetName() == NAME_StructProperty)
			{
				PatchStruct(LeafSegment.Type.GetParameter(0));
			}
			else if (LeafSegment.Type.GetName() == NAME_ArrayProperty || LeafSegment.Type.GetName() == NAME_SetProperty)
			{
				FPropertyTypeName InnerType = LeafSegment.Type.GetParameter(0);
				if (InnerType.GetName() == NAME_StructProperty)
				{
					PatchStruct(InnerType.GetParameter(0));
				}
			}
			else if (LeafSegment.Type.GetName() == NAME_MapProperty)
			{
				FPropertyTypeName KeyType = LeafSegment.Type.GetParameter(0);
				if (KeyType.GetName() == NAME_StructProperty)
				{
					PatchStruct(KeyType.GetParameter(0));
				}
				FPropertyTypeName ValType = LeafSegment.Type.GetParameter(1);
				if (ValType.GetName() == NAME_StructProperty)
				{
					PatchStruct(ValType.GetParameter(0));
				}
			}
		}
	}
}

#if WITH_EDITOR
namespace UE::Private::IDT
{
	/**
	 * Remove a source FPropertyPathName from an IDO if it's an unknown property.
	 * @param IDO - The instance data object that contains the source unknown property
	 * @param Owner - the instance associated with the IDO
	 * @param Params - contains a map with the following parameters
	 *		- ["src"] the source FPropertyPathName as a json object. If this doesn't point to an unknown property, the operation will be skipped
	 */
	EInstanceDataTransformResult RemoveProperty(TObjectPtr<UObject>& IDO, TObjectPtr<UObject>& Owner, const FPropertyPathName& BasePath, const FInstanceDataTransformParams& Params)
	{
		FUObjectSerializeContext* SerializeContext = FUObjectThreadContext::Get().GetSerializeContext();
		TGuardValue<bool> ScopedImpersonateProperties(SerializeContext->bImpersonateProperties, true);

		TSharedPtr<FPropertyPathNameTree> UnknownPropertyTree = FUnknownPropertyTree(Owner).FindOrCreate();
		FUnknownEnumNames UnknownEnumNames = FUnknownEnumNames(Owner);

		FPropertyPathName SrcPath;
		if (!ensureAlwaysMsgf(Params && FPropertyPathName::FromJsonValue(Params->TryGetField(TEXT("src")), SrcPath),
			TEXT("Failed to parse src parameter for a RemoveProperty IDT operation")))
		{
			return EInstanceDataTransformResult::Break;
		}
		InferMissingPathInfo(SrcPath, Owner->GetClass());

		if (UnknownPropertyTree->Remove(SrcPath))
		{
			// create a new IDO with the modified property tree
			IDO = UE::FPropertyBagRepository::Get().ReinstanceWithCachedUnknownPropertyTree(Owner);
		}

		return EInstanceDataTransformResult::Continue;
	};
	REGISTER_IDT_OPERATION(RemoveProperty);

	/**
	 * Map a source FPropertyPathName into a destination FPropertyPathName relative to an object.
	 * @param IDO - The instance data object that contains the source unknown property
	 * @param Owner - the instance associated with the IDO
	 * @param Params - contains a map with the following parameters
	 *		- ["src"] the source FPropertyPathName as a json object. If this doesn't point to an unknown property, the operation will be skipped
	 *		- ["dst"] the destination FPropertyPathName as a json object. If this points to a non-existent property, the path will be added to the new IDO instance as an unknown property
	 */
	EInstanceDataTransformResult RedirectProperty(TObjectPtr<UObject>& IDO, TObjectPtr<UObject>& Owner, const FPropertyPathName& BasePath, const FInstanceDataTransformParams& Params)
	{
		FUObjectSerializeContext* SerializeContext = FUObjectThreadContext::Get().GetSerializeContext();
		TGuardValue<bool> ScopedImpersonateProperties(SerializeContext->bImpersonateProperties, true);

		TSharedPtr<FPropertyPathNameTree> UnknownPropertyTree = FUnknownPropertyTree(Owner).FindOrCreate();
		FUnknownEnumNames UnknownEnumNames = FUnknownEnumNames(Owner);

		FPropertyPathName SrcPath = BasePath;
		if (!ensureAlwaysMsgf(Params && FPropertyPathName::FromJsonValue(Params->TryGetField(TEXT("src")), SrcPath),
			TEXT("Failed to parse src parameter for a RedirectProperty IDT operation")))
		{
			return EInstanceDataTransformResult::Break;
		}
		InferMissingPathInfo(SrcPath, Owner->GetClass());

		FPropertyPathName DstPath = BasePath;
		if (!ensureAlwaysMsgf(Params && FPropertyPathName::FromJsonValue(Params->TryGetField(TEXT("dst")), DstPath),
			TEXT("Failed to parse dst parameter for a RedirectProperty IDT operation")))
		{
			return EInstanceDataTransformResult::Break;
		}
		InferMissingPathInfo(DstPath, Owner->GetClass());


		if (UnknownPropertyTree->Remove(SrcPath))
		{
			FPropertyPathNameResolver DstInstanceValue(DstPath, Owner);
			if (!DstInstanceValue)
			{
				// DstPath is not in the Instance. This means we'll create a new unknown/loose property at DstPath
				UnknownPropertyTree->Add(DstPath);
			}

			// find value in old location (in the old IDO)
			FPropertyPathNameResolver SrcValue(SrcPath, IDO);
			check(SrcValue); // it should be impossible for SrcPath to be in the old unknown property tree and not be in the old IDO

			// create a new IDO with the modified property tree
			IDO = UE::FPropertyBagRepository::Get().ReinstanceWithCachedUnknownPropertyTree(Owner);

			// find destination location in the new IDO
			FPropertyPathNameResolver DstIDOValue(DstPath, IDO);
			check(DstIDOValue); // we should've just added this path to the IDO

			while (SrcValue && DstIDOValue) // because of wildcards in the path, it's possible that there's several values to copy!
			{
				TSharedPtr<FPropertyChangedChainEvent> IdoChangeEvent;
				DstIDOValue.BuildChangeEvent(IdoChangeEvent, EPropertyChangeType::ValueSet);

				// copy property from SrcValue to DstIDOValue (note that because we're using change events, the value will be changed in the instance as well)
				IDO->PreEditChange(IdoChangeEvent->PropertyChain);
				TryCopyOrConvert(SrcValue.Value, DstIDOValue.Value);
				IDO->PostEditChangeChainProperty(*IdoChangeEvent);

				/*
					because containers may contain more than one instance of a struct being redirected, we redirect them all by using wildcards in the path. 
					FPropertyPathName wildcards are resolved by treating INDEX_NONE as "all indices of this container". FPropertyPathNameResolver will resove 
					the 0th index first, then Next() will iterate to the next one
				*/
				SrcValue.Next();
				DstIDOValue.Next();
			}

			// this should never fail unless a user has used wildcards in the path they manually wrote into the IDT
			ensureMsgf(!SrcValue && !DstIDOValue, TEXT("An IDT ran that operates on every element of a container but the source and destination had a " 
				"different number of elements! This may have caused corruption in your data. Save at your own risk."));
		}

		return EInstanceDataTransformResult::Continue;
	};
	REGISTER_IDT_OPERATION(RedirectProperty);
}
#endif

namespace UE
{
	bool PatchInstanceDataObject(TObjectPtr<UObject>& IDO, TObjectPtr<UObject>& Owner)
	{
		check(IDO);
		check(Owner);

		// find and run class IDTs
		if (const TArray<TSharedPtr<Private::FInstanceDataTransform>>* IDTs = Private::FInstanceDataTransformRepository::Get().FindTransforms(Owner->GetClass()))
		{
			for (const TSharedPtr<Private::FInstanceDataTransform>& IDT : *IDTs)
			{
				FPropertyPathName RootPath; // class IDTs operate at the root of the class
				Private::EInstanceDataTransformResult Result = IDT->Func(IDO, Owner, RootPath, IDT->Args);
				if (Result == Private::EInstanceDataTransformResult::Break)
				{
					break;
				}
			}
		}

		// find and run struct IDTs
		Private::PatchStructs(IDO, Owner);

		return true;
	}

}

#endif // !UE_BUILD_SHIPPING_WITH_EDITOR && WITH_EDITORONLY_DATA 
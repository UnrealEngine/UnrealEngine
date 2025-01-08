// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	RigVMTypeUtils.h: Module implementation.
=============================================================================*/

#include "RigVMTypeUtils.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/UserDefinedEnum.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UObject/LinkerLoad.h"

namespace RigVMTypeUtils
{
	const TCHAR* TypeString::Bool = TEXT("bool");
	const TCHAR* TypeString::Float = TEXT("float");
	const TCHAR* TypeString::Double = TEXT("double");
	const TCHAR* TypeString::Int = TEXT("int");
	const TCHAR* TypeString::Int32 = TEXT("int32");
	const TCHAR* TypeString::Int64 = TEXT("int64");
	const TCHAR* TypeString::UInt8 = TEXT("uint8");
	const TCHAR* TypeString::UInt32 = TEXT("uint32");
	const TCHAR* TypeString::UInt64 = TEXT("uint64");
	const TCHAR* TypeString::FName = TEXT("FName");
	const TCHAR* TypeString::FString = TEXT("FString");
	const TCHAR* TypeString::FText = TEXT("FText");
	const TCHAR* TypeString::BoolArray = TEXT("TArray<bool>");
	const TCHAR* TypeString::FloatArray = TEXT("TArray<float>");
	const TCHAR* TypeString::DoubleArray = TEXT("TArray<double>");
	const TCHAR* TypeString::Int32Array = TEXT("TArray<int32>");
	const TCHAR* TypeString::Int64Array = TEXT("TArray<int64>");
	const TCHAR* TypeString::UInt8Array = TEXT("TArray<uint8>");
	const TCHAR* TypeString::UInt32Array = TEXT("TArray<uint32>");
	const TCHAR* TypeString::UInt64Array = TEXT("TArray<uint64>");
	const TCHAR* TypeString::FNameArray = TEXT("TArray<FName>");
	const TCHAR* TypeString::FStringArray = TEXT("TArray<FString>");
	const TCHAR* TypeString::FTextArray = TEXT("TArray<FText>");

	const FLazyName TypeName::Bool = TEXT("bool");
	const FLazyName TypeName::Float = TEXT("float");
	const FLazyName TypeName::Double = TEXT("double");
	const FLazyName TypeName::Int = TEXT("int");
	const FLazyName TypeName::Int32 = TEXT("int32");
	const FLazyName TypeName::Int64 = TEXT("int64");
	const FLazyName TypeName::UInt8 = TEXT("uint8");
	const FLazyName TypeName::UInt32 = TEXT("uint32");
	const FLazyName TypeName::UInt64 = TEXT("uint64");
	const FLazyName TypeName::FName = TEXT("FName");
	const FLazyName TypeName::FString = TEXT("FString");
	const FLazyName TypeName::FText = TEXT("FText");
	const FLazyName TypeName::BoolArray = TEXT("TArray<bool>");
	const FLazyName TypeName::FloatArray = TEXT("TArray<float>");
	const FLazyName TypeName::DoubleArray = TEXT("TArray<double>");
	const FLazyName TypeName::Int32Array = TEXT("TArray<int32>");
	const FLazyName TypeName::Int64Array = TEXT("TArray<int64>");
	const FLazyName TypeName::UInt8Array = TEXT("TArray<uint8>");
	const FLazyName TypeName::UInt32Array = TEXT("TArray<uint32>");
	const FLazyName TypeName::UInt64Array = TEXT("TArray<uint64>");
	const FLazyName TypeName::FNameArray = TEXT("TArray<FName>");
	const FLazyName TypeName::FStringArray = TEXT("TArray<FString>");
	const FLazyName TypeName::FTextArray = TEXT("TArray<FText>");
	
	const TRigVMTypeIndex TypeIndex::Execute = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::ExecuteArray = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::Bool = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::Float = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::Double = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::Int32 = INDEX_NONE;
	const TRigVMTypeIndex TypeIndex::Int64 = INDEX_NONE;
	const TRigVMTypeIndex TypeIndex::UInt32 = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::UInt64 = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::UInt8 = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::FName = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::FString = INDEX_NONE;
	const TRigVMTypeIndex TypeIndex::FText = INDEX_NONE;
	const TRigVMTypeIndex TypeIndex::WildCard = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::BoolArray = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::FloatArray = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::DoubleArray = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::Int32Array = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::Int64Array = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::UInt8Array = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::UInt32Array = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::UInt64Array = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::FNameArray = INDEX_NONE;	
	const TRigVMTypeIndex TypeIndex::FStringArray = INDEX_NONE;
	const TRigVMTypeIndex TypeIndex::FTextArray = INDEX_NONE;
	const TRigVMTypeIndex TypeIndex::WildCardArray = INDEX_NONE;

	const FRigVMType Types::Bool;
	const FRigVMType Types::Float;
	const FRigVMType Types::Double;
	const FRigVMType Types::Int32;
	const FRigVMType Types::Int64;
	const FRigVMType Types::UInt8;
	const FRigVMType Types::UInt32;
	const FRigVMType Types::UInt64;
	const FRigVMType Types::FName;
	const FRigVMType Types::FString;
	const FRigVMType Types::FText;
	const FRigVMType Types::WildCard;
	const FRigVMType Types::BoolArray;
	const FRigVMType Types::FloatArray;
	const FRigVMType Types::DoubleArray;
	const FRigVMType Types::Int32Array;
	const FRigVMType Types::Int64Array;
	const FRigVMType Types::UInt8Array;
	const FRigVMType Types::UInt32Array;
	const FRigVMType Types::UInt64Array;
	const FRigVMType Types::FNameArray;
	const FRigVMType Types::FStringArray;
	const FRigVMType Types::FTextArray;
	const FRigVMType Types::WildCardArray;
}

UObject* RigVMTypeUtils::UserDefinedTypeFromCPPType(FString& InOutCPPType, const FRigVMUserDefinedTypeResolver* InTypeResolver)
{
	const FString OriginalTypeName = InOutCPPType;
	UObject* CPPTypeObject = nullptr;
	InOutCPPType.Reset();

	// try to resolve the type name using a path name potentially
	if(InOutCPPType.IsEmpty() && InTypeResolver != nullptr && InTypeResolver->IsValid())
	{
		FString TypeNameToLookUp = OriginalTypeName;
		while(IsArrayType(TypeNameToLookUp))
		{
			TypeNameToLookUp = BaseTypeFromArrayType(TypeNameToLookUp);
		}

		// Ask the resolver to the name of the user-defined struct/enum to an object.
		// For example FUserDefinedStruct_23E408214EE9E6DA5BFADDA0F9F4F577 -> /Game/Animation/MyUserDefinedStruct.MyUserDefinedStruct
		CPPTypeObject = InTypeResolver->GetTypeObjectByName(TypeNameToLookUp); 
		if(CPPTypeObject)
		{
			InOutCPPType = PostProcessCPPType(OriginalTypeName, CPPTypeObject);
			return CPPTypeObject;
		}
	}

#if WITH_EDITOR
	
	// potentially this type hasn't been loaded yet. Let's try again by visiting relevant assets
	if(InOutCPPType.IsEmpty())
	{
		const IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();

		InOutCPPType = OriginalTypeName;
		while(IsArrayType(InOutCPPType))
		{
			InOutCPPType = BaseTypeFromArrayType(InOutCPPType);
		}

		if(OriginalTypeName.Contains(TEXT("FUserDefinedStruct_")))
		{
			static const FLazyName GuidTag(GET_MEMBER_NAME_CHECKED(UUserDefinedStruct, Guid));

			TArray<FAssetData> AssetDataList;
			AssetRegistry.GetAssetsByClass(UUserDefinedStruct::StaticClass()->GetClassPathName(), AssetDataList, true);

			// Temporary workaround:
			// User Defined Struct has been moved from Engine to CoreUObject at CL34495787 for UE-216472
			// But currently the AssetRegistry is not applying CoreRedirects to the ClassPath, so searching using the latest class path
			// will not give the complete list of assets.
			// To get the complete list, we need to search again using old names of the class. 
			// This can be removed once the AssetRegistry issue (UE-168245) is fixed
			TArray<FString> OldPathNames = FLinkerLoad::FindPreviousPathNamesForClass(UUserDefinedStruct::StaticClass()->GetClassPathName().ToString(), false);
			for (const FString& OldPathName : OldPathNames)
			{
				AssetRegistry.GetAssetsByClass( FTopLevelAssetPath(OldPathName), AssetDataList, true);
			}

			// first pass - try to find it using the tag
			if(CPPTypeObject == nullptr)
			{
				for(const FAssetData& AssetData : AssetDataList)
				{
					if(AssetData.FindTag(GuidTag))
					{
						const FString GuidBasedName = GetUniqueStructTypeName(AssetData.GetTagValueRef<FGuid>(GuidTag));
						if(GuidBasedName == InOutCPPType)
						{
							if(UUserDefinedStruct* UserDefinedStruct = Cast<UUserDefinedStruct>(AssetData.GetAsset()))
							{
								CPPTypeObject = UserDefinedStruct;
								InOutCPPType = PostProcessCPPType(OriginalTypeName, CPPTypeObject);
								return CPPTypeObject;
							}
						}
					}
				}
			}

			// second pass - deal with the ones that don't have a tag and force load them
			if(CPPTypeObject == nullptr)
			{
				for(const FAssetData& AssetData : AssetDataList)
				{
					if(AssetData.FindTag(GuidTag))
					{
						continue;
					}

					if(UUserDefinedStruct* UserDefinedStruct = Cast<UUserDefinedStruct>(AssetData.GetAsset()))
					{
						const FString GuidBasedName = GetUniqueStructTypeName(UserDefinedStruct);
						if(GuidBasedName == InOutCPPType)
						{
							CPPTypeObject = UserDefinedStruct;
							InOutCPPType = PostProcessCPPType(OriginalTypeName, CPPTypeObject);
							return CPPTypeObject;
						}
					}
				}
			}
		}
		else
		{
			TArray<FAssetData> AssetDataList;
			AssetRegistry.GetAssetsByClass(UUserDefinedEnum::StaticClass()->GetClassPathName(), AssetDataList, true);

			for(const FAssetData& AssetData : AssetDataList)
			{
				if(UUserDefinedEnum* UserDefinedEnum = Cast<UUserDefinedEnum>(AssetData.GetAsset()))
				{
					const FString EnumCPPName = UserDefinedEnum->GetName();
					if(EnumCPPName == InOutCPPType)
					{
						CPPTypeObject = UserDefinedEnum;
						InOutCPPType = PostProcessCPPType(OriginalTypeName, CPPTypeObject);
						return CPPTypeObject;
					}
				}
			}
		}
	}
#endif

	return CPPTypeObject;
}

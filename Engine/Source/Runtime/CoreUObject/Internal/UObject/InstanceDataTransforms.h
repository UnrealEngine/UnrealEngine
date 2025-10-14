// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Containers/UnrealString.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Misc/DateTime.h"
#include "Misc/NotNull.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Object.h"

#if !UE_BUILD_SHIPPING_WITH_EDITOR && WITH_EDITORONLY_DATA 

class FJsonObject;
struct FTopLevelAssetPath;
namespace UE { class FPropertyPathName; }
namespace UE::Private { struct FRegesterInstanceDataTransformHelper; }

namespace UE::Private::IDT
{
	using FTransformParams = TSharedPtr<FJsonObject>;
	enum ETransformResult
	{
		Break,
		Continue
	};
	using FTransformFunction = TFunction<ETransformResult(TObjectPtr<UObject>& IDO, TObjectPtr<UObject>& Owner, const FPropertyPathName& BasePath, const FTransformParams&)>;
}

namespace UE
{
	class FInstanceDataTransforms
	{
	public:
		using FTransformParams = UE::Private::IDT::FTransformParams;
		using ETransformResult = UE::Private::IDT::ETransformResult;
		using FTransformFunction = UE::Private::IDT::FTransformFunction;

		COREUOBJECT_API static FInstanceDataTransforms& Get();

		COREUOBJECT_API void WriteInstanceDataTransform(UStruct& ClassOrStruct, const FString& OpCode, const FTransformParams& Params);
		COREUOBJECT_API TObjectPtr<UObject> PatchInstanceDataObject(TNotNull<UObject*> IDO, TNotNull<UObject*> Owner);

	private:
		struct FTransform
		{
			FTransformParams Args;
			FTransformFunction Func;
		};

		const TArray<TSharedPtr<FInstanceDataTransforms::FTransform>>* FindTransformsInternal(const FTopLevelAssetPath& ClassPath);
		const TArray<TSharedPtr<FInstanceDataTransforms::FTransform>>* FindTransformsInternal(const TNotNull<UStruct*> Struct);

		void ReadConfigFile(const FString& ConfigFilepath);

		friend Private::FRegesterInstanceDataTransformHelper;
		void RegisterOperation(FStringView Name, FTransformFunction Function);

		void PatchClass(TObjectPtr<UObject>& IDO, TObjectPtr<UObject>& Owner);
		void PatchStructs(TObjectPtr<UObject>& IDO, TObjectPtr<UObject>& Owner);

		TMap<FString, FDateTime> ConfigFileLastReadTime;
		TMap<FTopLevelAssetPath, TArray<TSharedPtr<FTransform>>> StructPathToIDTs;
		TMap<FString, FTransformFunction> RegisteredOperations;
	};
}

#endif // !UE_BUILD_SHIPPING_WITH_EDITOR && WITH_EDITORONLY_DATA 
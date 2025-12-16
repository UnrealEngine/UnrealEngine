// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/SystemPrivate.h"


namespace UE::Mutable::Private
{
	class FProgramCache;
	class FInstance;
	class FExtensionData;
	struct FProgram;
	class FModel;
	class FParameters;
	class FSystem;
	class String;

	struct FScheduledOpInline
	{
		explicit FScheduledOpInline(OP::ADDRESS InAt = 0, const uint16 InStage = 0, const uint16 InExecutionIndex = 0, bool bInEvaluate = true) :
			At(InAt),
			Stage(InStage),
			bEvaluate(bInEvaluate),
			ExecutionIndex(InExecutionIndex)
		{
		}

		explicit FScheduledOpInline(OP::ADDRESS InAt, const FScheduledOpInline& InOpTemplate) :
			At(InAt),
			bEvaluate(InOpTemplate.bEvaluate),
			ExecutionIndex(InOpTemplate.ExecutionIndex)
		{
		}
		
		explicit FScheduledOpInline(OP::ADDRESS InAt, const FScheduledOpInline& InOpTemplate, bool bInEvaluate) :
			At(InAt),
			bEvaluate(bInEvaluate),
			ExecutionIndex(InOpTemplate.ExecutionIndex)
		{
		}
		
		FScheduledOpInline(const FScheduledOpInline& InOpTemplate, uint16 InStage) :
			At(InOpTemplate.At),
         	Stage(InStage),
			bEvaluate(InOpTemplate.bEvaluate),
			ExecutionIndex(InOpTemplate.ExecutionIndex)
		{
		}

		bool operator==(const FScheduledOpInline& Other) const;

		OP::ADDRESS At = 0;
		uint8 Stage = 0;
		uint8 bEvaluate = 0;
		uint16 ExecutionIndex = 0;
		OP::ADDRESS CustomState = 0;
	};


	uint32 GetTypeHash(const FScheduledOpInline& Op);


	struct FCacheAddressInline
	{
		FCacheAddressInline(const OP::ADDRESS& InAt)
		{
			At = InAt;
		}
		
		FCacheAddressInline(const FScheduledOpInline& Item)
		{
			At = Item.At;
			ExecutionIndex = Item.ExecutionIndex;
		}
		
		OP::ADDRESS At = 0;
		uint16 ExecutionIndex = 0;

		bool operator==(const FCacheAddressInline&) const = default;
	};


	uint32 GetTypeHash(const FCacheAddressInline& Address);


	class FOpSet
	{
	public:
		FOpSet(int32 NumElements);

		bool Contains(const FCacheAddressInline& Item);

		void Add(const FCacheAddressInline& Item);

	private:
		TBitArray<> Index0;
		TSet<FCacheAddressInline> IndexOther;
	};
	
	using FStackValue = TVariant<bool, int32, float, TManagedPtr<const String>, TManagedPtr<const FExtensionData>, TManagedPtr<const FInstance>, TManagedPtr<const FMaterial>> ;

	class FStack : public TArray<FStackValue, TInlineAllocator<32>>
	{
	public:
		FStackValue Pop();
	};
	
	class CodeRunnerBegin
	{
	public:
		MUTABLERUNTIME_API CodeRunnerBegin(
			const TSharedPtr<const FModel>& InModel,
			const TSharedPtr<const FParameters>& InParams,
			const TSharedPtr<FProgramCache>& InProgramCache,
			const TSharedPtr<FMeshIdRegistry>& InMeshIdRegistry,
			const TSharedPtr<FImageIdRegistry>& InImageIdRegistry,
			const TSharedPtr<FMaterialIdRegistry>& InMaterialIdRegistry,
			const TSharedPtr<FSkeletalMeshIdRegistry>& InSkeletalMeshIdRegistry,
			const TSharedPtr<FPassthroughObjectLoader>& InPassthroughObjectLoader,
			const FScheduledOpInline& InRoot,
			uint32 InLodMask);

		TManagedPtr<const FInstance> RunCode(const FScheduledOpInline& Root);
		
	private:
		FScheduledOpInline PopOp();
		
		void PushOp(const FScheduledOpInline& Item);
		
		void StoreInt(const FCacheAddressInline& To, int32 Value);
		
		void StoreFloat(const FCacheAddressInline& To, float Value);
		
		void StoreBool(const FCacheAddressInline& To, bool Value);
		
		void StoreInstance(const FCacheAddressInline& To, const TManagedPtr<const FInstance>& Value);
		
		void StoreString(const FCacheAddressInline& To, const TManagedPtr<const String>& Value);
		
		void StoreExtensionData(const FCacheAddressInline& To, const TManagedPtr<const FExtensionData>& Value);

		void StoreNone(const FCacheAddressInline& To);

		void StoreMaterial(const FCacheAddressInline& To, const TManagedPtr<const FMaterial>& Value);

		int32 LoadInt(const FCacheAddressInline& To);

		float LoadFloat(const FCacheAddressInline& To);

		bool LoadBool(const FCacheAddressInline& To);
		
		TManagedPtr<const FInstance> LoadInstance(const FCacheAddressInline& To);

		TManagedPtr<const String> LoadString(const FCacheAddressInline& To);

		TManagedPtr<const FExtensionData> LoadExtensionData(const FCacheAddressInline& To);

		TManagedPtr<const FMaterial> LoadMaterial(const FCacheAddressInline& To);
		
		TSharedPtr<const FModel> Model;
		TSharedPtr<const FParameters> Params;

		FProgram& Program;
		
		uint32 LodMask;

		TArray<FScheduledOpInline, TInlineAllocator<256, TAlignedHeapAllocator<PLATFORM_CACHE_LINE_SIZE>>> Items;

		FStack Stack;
		
		FOpSet Executed;

		TMap<FCacheAddressInline, float> ResultsFloat;
		TMap<FCacheAddressInline, bool> ResultsBool;
		TMap<FCacheAddressInline, int32> ResultsInt;
		TMap<FCacheAddressInline, TManagedPtr<const FInstance>> ResultsInstance;
		TMap<FCacheAddressInline, TManagedPtr<const String>> ResultsString;
		TMap<FCacheAddressInline, TManagedPtr<const FExtensionData>> ResultsExtensionData;
		TMap<FCacheAddressInline, TManagedPtr<const FMaterial>> ResultsMaterial;

		TSharedPtr<FProgramCache> ProgramCache;

		TSharedPtr<FMeshIdRegistry> MeshIdRegistry;
		TSharedPtr<FImageIdRegistry> ImageIdRegistry;
		TSharedPtr<FMaterialIdRegistry> MaterialIdRegistry;
		TSharedPtr<FSkeletalMeshIdRegistry> SkeletalMeshIdRegistry;

		TSharedPtr<FPassthroughObjectLoader> PassthroughObjectLoader;
	};
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGContext.h"
#include "PCGParamData.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGDataDescription.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGPointData.h"
#include "HAL/PlatformString.h"
#include "Metadata/PCGMetadata.h"
#include "Misc/ScopeExit.h"
#include "Tests/EnsureScope.h"
#include "Tests/PCGTestsCommon.h"
#include "Compute/Packing/PCGDataCollectionPacking.h"

#if WITH_EDITOR

namespace PCGPackingTests
{
	// Keep the former scalar encoder as an independent reference for the batched upload path.
	bool PackReferenceValue(const FPCGMetadataAttributeBase* InAttributeBase, const FPCGKernelAttributeDesc& InAttributeDesc, PCGMetadataEntryKey InEntryKey, const TArray<FString>& InStringTable, TArray<uint32>& OutPackedDataCollection, uint32& InOutAddressUints)
	{
		check(InAttributeBase);

		const PCGMetadataValueKey ValueKey = InAttributeBase->GetValueKey(InEntryKey);
		const int16 TypeId = InAttributeBase->GetTypeId();
		const int StrideBytes = PCGDataDescriptionHelpers::GetAttributeTypeStrideBytes(InAttributeDesc.GetAttributeKey().GetType());

		switch (TypeId)
		{
		case PCG::Private::MetadataTypes<bool>::Id:
		{
			const FPCGMetadataAttribute<bool>* Attribute = static_cast<const FPCGMetadataAttribute<bool>*>(InAttributeBase);
			const bool Value = Attribute->GetValue(ValueKey);
			check(StrideBytes == 4);
			OutPackedDataCollection[InOutAddressUints++] = Value;
			break;
		}
		case PCG::Private::MetadataTypes<float>::Id:
		{
			const FPCGMetadataAttribute<float>* Attribute = static_cast<const FPCGMetadataAttribute<float>*>(InAttributeBase);
			const float Value = Attribute->GetValue(ValueKey);
			check(StrideBytes == 4);
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(Value);
			break;
		}
		case PCG::Private::MetadataTypes<double>::Id:
		{
			const FPCGMetadataAttribute<double>* Attribute = static_cast<const FPCGMetadataAttribute<double>*>(InAttributeBase);
			const double Value = Attribute->GetValue(ValueKey);
			check(StrideBytes == 4);
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value));
			break;
		}
		case PCG::Private::MetadataTypes<int32>::Id:
		{
			const FPCGMetadataAttribute<int32>* Attribute = static_cast<const FPCGMetadataAttribute<int32>*>(InAttributeBase);
			const int32 Value = Attribute->GetValue(ValueKey);
			check(StrideBytes == 4);
			OutPackedDataCollection[InOutAddressUints++] = Value;
			break;
		}
		case PCG::Private::MetadataTypes<int64>::Id:
		{
			const FPCGMetadataAttribute<int64>* Attribute = static_cast<const FPCGMetadataAttribute<int64>*>(InAttributeBase);
			const int64 Value = Attribute->GetValue(ValueKey);
			check(StrideBytes == 4);
			OutPackedDataCollection[InOutAddressUints++] = Value;
			break;
		}
		case PCG::Private::MetadataTypes<FVector2D>::Id:
		{
			const FPCGMetadataAttribute<FVector2D>* Attribute = static_cast<const FPCGMetadataAttribute<FVector2D>*>(InAttributeBase);
			const FVector2D Value = Attribute->GetValue(ValueKey);
			check(StrideBytes == 8);
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.X));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.Y));
			break;
		}
		case PCG::Private::MetadataTypes<FRotator>::Id:
		{
			const FPCGMetadataAttribute<FRotator>* Attribute = static_cast<const FPCGMetadataAttribute<FRotator>*>(InAttributeBase);
			const FRotator Value = Attribute->GetValue(ValueKey);
			check(StrideBytes == 12);
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.Pitch));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.Yaw));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.Roll));
			break;
		}
		case PCG::Private::MetadataTypes<FVector>::Id:
		{
			const FPCGMetadataAttribute<FVector>* Attribute = static_cast<const FPCGMetadataAttribute<FVector>*>(InAttributeBase);
			const FVector Value = Attribute->GetValue(ValueKey);
			check(StrideBytes == 12);
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.X));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.Y));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.Z));
			break;
		}
		case PCG::Private::MetadataTypes<FVector4>::Id:
		{
			const FPCGMetadataAttribute<FVector4>* Attribute = static_cast<const FPCGMetadataAttribute<FVector4>*>(InAttributeBase);
			const FVector4 Value = Attribute->GetValue(ValueKey);
			check(StrideBytes == 16);
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.X));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.Y));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.Z));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.W));
			break;
		}
		case PCG::Private::MetadataTypes<FQuat>::Id:
		{
			const FPCGMetadataAttribute<FQuat>* Attribute = static_cast<const FPCGMetadataAttribute<FQuat>*>(InAttributeBase);
			const FQuat Value = Attribute->GetValue(ValueKey);
			check(StrideBytes == 16);
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.X));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.Y));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.Z));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Value.W));
			break;
		}
		case PCG::Private::MetadataTypes<FTransform>::Id:
		{
			const FPCGMetadataAttribute<FTransform>* Attribute = static_cast<const FPCGMetadataAttribute<FTransform>*>(InAttributeBase);
			const FTransform Transform = Attribute->GetValue(ValueKey);

			const bool bIsRotationNormalized = Transform.IsRotationNormalized();
			if (!bIsRotationNormalized)
			{
				UE_LOGF(LogPCG, Error, "Tried to pack attribute '%ls' of type Transform for GPU data collection, but the transform's rotation is not normalized (%f, %f, %f, %f). Using identity instead.",
					*InAttributeBase->Name.ToString(), Transform.GetRotation().X, Transform.GetRotation().Y, Transform.GetRotation().Z, Transform.GetRotation().W);
			}

			// Note: ToMatrixWithScale() crashes if the transform is not normalized.
			const FMatrix Matrix = bIsRotationNormalized ? Transform.ToMatrixWithScale() : FMatrix::Identity;

			check(StrideBytes == 64);
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[0][0]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[1][0]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[2][0]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[3][0]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[0][1]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[1][1]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[2][1]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[3][1]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[0][2]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[1][2]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[2][2]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[3][2]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[0][3]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[1][3]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[2][3]));
			OutPackedDataCollection[InOutAddressUints++] = FMath::AsUInt(static_cast<float>(Matrix.M[3][3]));

			break;
		}
		case PCG::Private::MetadataTypes<FString>::Id:
		{
			// String stored as an integer for reading/writing in kernel, and accompanying string table in data description.
			const FPCGMetadataAttribute<FString>* Attribute = static_cast<const FPCGMetadataAttribute<FString>*>(InAttributeBase);
			const int32 Value = InStringTable.IndexOfByKey(Attribute->GetValue(ValueKey));
			check(StrideBytes == 4);
			OutPackedDataCollection[InOutAddressUints++] = Value;
			break;
		}
		case PCG::Private::MetadataTypes<FSoftObjectPath>::Id:
		{
			// SOP path string stored as an integer for reading/writing in kernel, and accompanying string table in data description.
			const FPCGMetadataAttribute<FSoftObjectPath>* Attribute = static_cast<const FPCGMetadataAttribute<FSoftObjectPath>*>(InAttributeBase);
			const int32 Value = InStringTable.IndexOfByKey(Attribute->GetValue(ValueKey).ToString());
			check(StrideBytes == 4);
			OutPackedDataCollection[InOutAddressUints++] = Value;
			break;
		}
		case PCG::Private::MetadataTypes<FSoftClassPath>::Id:
		{
			// SCP path string stored as an integer for reading/writing in kernel, and accompanying string table in data description.
			const FPCGMetadataAttribute<FSoftClassPath>* Attribute = static_cast<const FPCGMetadataAttribute<FSoftClassPath>*>(InAttributeBase);
			const int32 Value = InStringTable.IndexOfByKey(Attribute->GetValue(ValueKey).ToString());
			check(StrideBytes == 4);
			OutPackedDataCollection[InOutAddressUints++] = Value;
			break;
		}
		case PCG::Private::MetadataTypes<FName>::Id:
		{
			// FNames are currently stored in string table so use same logic as string.
			const FPCGMetadataAttribute<FName>* Attribute = static_cast<const FPCGMetadataAttribute<FName>*>(InAttributeBase);
			const int32 Value = InStringTable.IndexOfByKey(Attribute->GetValue(ValueKey).ToString());
			check(StrideBytes == 4);
			OutPackedDataCollection[InOutAddressUints++] = Value;
			break;
		}
		default:
			return false;
		}

		return true;
	}

	template <typename T>
	bool PopulateAttribute(FAutomationTestBase& Test, UPCGMetadata* Metadata, FName Name, const T& Default, const T& First, const T& Second, int32 Count)
	{
		FPCGMetadataAttribute<T>* Attribute = Metadata->CreateAttribute<T>(Name, Default, false, false);
		Test.TestNotNull(TEXT("Created attribute"), Attribute);
		if (Attribute == nullptr)
		{
			return false;
		}

		for (int32 Index = 0; Index < Count; ++Index)
		{
			// Leave some entries unmapped to exercise the default-value path.
			if (Index % 7 != 0)
			{
				Attribute->SetValue(Index, Index % 3 == 0 ? First : Second);
			}
		}

		return true;
	}
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataCollectionPackingTest, FPCGTestBaseClass, "Plugins.PCG.Compute.Packing.BulkMetadata", PCGTestsCommon::TestFlags)

bool FPCGDataCollectionPackingTest::RunTest(const FString& Parameters)
{
	using namespace PCGPackingTests;
	for (int32 Representation = 0; Representation < 3; ++Representation)
	{
		for (int32 Count : {0, 1, 3, 10, 255, 256, 257, 513})
		{
			for (int32 Pattern = 0; Pattern < 3; ++Pattern)
			{
				AddInfo(FString::Printf(TEXT("Representation=%d Count=%d Pattern=%d"), Representation, Count, Pattern));
				UPCGParamData* Parent = NewObject<UPCGParamData>();
				TestNotNull(TEXT("Parent"), Parent);
				if (Parent == nullptr)
				{
					return false;
				}

				UPCGMetadata* Metadata = Parent->MutableMetadata();
				TestNotNull(TEXT("Metadata"), Metadata);
				if (Metadata == nullptr)
				{
					return false;
				}

				for (int32 Index = 0; Index < Count; ++Index)
				{
					Metadata->AddEntry();
				}

				bool bAttributesCreated = true;
				bAttributesCreated &= PopulateAttribute<bool>(*this, Metadata, "Attrbool", false, true, false, Count);
				bAttributesCreated &= PopulateAttribute<float>(*this, Metadata, "Attrfloat", -0.0f, 1.25f, -3.5f, Count);
				bAttributesCreated &= PopulateAttribute<double>(*this, Metadata, "Attrdouble", -0.0, 1.123456789, -7.23456789, Count);
				bAttributesCreated &= PopulateAttribute<int32>(*this, Metadata, "Attrint32", -17, 31, 59, Count);
				bAttributesCreated &= PopulateAttribute<int64>(*this, Metadata, "Attrint64", -17ll, 4294967297ll, -4294967298ll, Count);
				bAttributesCreated &= PopulateAttribute<FVector2D>(*this, Metadata, "AttrFVector2D", FVector2D::ZeroVector, FVector2D(1.25, -2.5), FVector2D(-3.5, 4.25), Count);
				bAttributesCreated &= PopulateAttribute<FRotator>(*this, Metadata, "AttrFRotator", FRotator::ZeroRotator, FRotator(12.5, -22.0, 3.0), FRotator(-33.0, 4.25, 15.0), Count);
				bAttributesCreated &= PopulateAttribute<FVector>(*this, Metadata, "AttrFVector", FVector::ZeroVector, FVector(1.25, -2.5, 3.75), FVector(-3.5, 4.25, -5.0), Count);
				bAttributesCreated &= PopulateAttribute<FVector4>(*this, Metadata, "AttrFVector4", FVector4(0, 0, 0, 0), FVector4(1.25, -2.5, 3.75, 4.0), FVector4(-3.5, 4.25, -5.0, 6.0), Count);
				bAttributesCreated &= PopulateAttribute<FQuat>(*this, Metadata, "AttrFQuat", FQuat::Identity, FQuat(FRotator(10.0, 20.0, 30.0)), FQuat(FRotator(-30.0, 50.0, 70.0)), Count);
				bAttributesCreated &= PopulateAttribute<FTransform>(*this, Metadata, "AttrFTransform", FTransform::Identity, FTransform(FRotator(10, 20, 30), FVector(1, 2, 3), FVector(2, 3, 4)), FTransform(FRotator(-10, 50, 20), FVector(-3, 5, 7), FVector(1, 4, 2)), Count);
				bAttributesCreated &= PopulateAttribute<FString>(*this, Metadata, "AttrFString", FString(), FString(TEXT("RepeatedMesh")), FString(TEXT("OtherMesh")), Count);
				bAttributesCreated &= PopulateAttribute<FSoftObjectPath>(*this, Metadata, "AttrFSoftObjectPath", FSoftObjectPath(), FSoftObjectPath(TEXT("/Game/One.One")), FSoftObjectPath(TEXT("/Game/Two.Two")), Count);
				bAttributesCreated &= PopulateAttribute<FSoftClassPath>(*this, Metadata, "AttrFSoftClassPath", FSoftClassPath(), FSoftClassPath(TEXT("/Game/One.One_C")), FSoftClassPath(TEXT("/Game/Two.Two_C")), Count);
				bAttributesCreated &= PopulateAttribute<FName>(*this, Metadata, "AttrFName", NAME_None, FName("First_12"), FName("Second_34"), Count);
				if (!bAttributesCreated)
				{
					return false;
				}

				UPCGData* Input = Parent;
				UPCGBasePointData* Points = nullptr;
				if (Representation != 0)
				{
					Points = Representation == 1 ? static_cast<UPCGBasePointData*>(NewObject<UPCGPointData>()) : NewObject<UPCGPointArrayData>();
					TestNotNull(TEXT("Points"), Points);
					if (Points == nullptr)
					{
						return false;
					}

					UPCGMetadata* ChildMetadata = Points->MutableMetadata();
					TestNotNull(TEXT("Child metadata"), ChildMetadata);
					if (ChildMetadata == nullptr)
					{
						return false;
					}

					ChildMetadata->Initialize(Metadata);
					Points->SetNumPoints(Count);
					TPCGValueRange<int64> Keys = Points->GetMetadataEntryValueRange();
					for (int32 Index = 0; Index < Count; ++Index)
					{
						Keys[Index] = Pattern == 0 ? FMath::Min(Count - 1, 1) :
							(Pattern == 1 ? (Index / 19) % FMath::Min(Count, 3) : (Index % 23 == 0 ? PCGInvalidEntryKey : Count - 1 - Index));
					}

					Input = Points;
				}

				FPCGDataCollection Inputs;
				FPCGTaggedData& Ignored = Inputs.TaggedData.Emplace_GetRef();
				Ignored.Data = Parent;
				Ignored.Pin = "Other";
				FPCGTaggedData& Tagged = Inputs.TaggedData.Emplace_GetRef();
				Tagged.Data = Input;
				Tagged.Pin = PCGPinConstants::DefaultInputLabel;
				Tagged.Tags.Add(TEXT("PreservedTag"));
				FPCGContext* Context = new FPCGContext;
				ON_SCOPE_EXIT { FPCGContext::Release(Context); };

				UPCGComputeGraph* Graph = NewObject<UPCGComputeGraph>();
				UPCGDataBinding* Binding = NewObject<UPCGDataBinding>();
				TestNotNull(TEXT("Graph"), Graph);
				TestNotNull(TEXT("Binding"), Binding);
				if (Graph == nullptr || Binding == nullptr)
				{
					return false;
				}

				Binding->Initialize(Graph, Context);
				Binding->GetInputDataCollectionMutable() = Inputs;
				Binding->InitializeTables(Context);
				TSharedPtr<FPCGDataCollectionDesc> CollectionDesc = FPCGDataCollectionDesc::MakeShared();
				TestNotNull(TEXT("Description"), CollectionDesc.Get());
				if (CollectionDesc == nullptr)
				{
					return false;
				}

				FPCGDataDesc& Desc = CollectionDesc->GetDataDescriptionsMutable().Emplace_GetRef(Tagged, Binding);
				TArray<uint32> Packed;
				PCGDataCollectionPackingHelpers::PackDataCollection(Inputs, CollectionDesc, Tagged.Pin, Binding, Packed);
				for (const FPCGKernelAttributeDesc& AttrDesc : Desc.GetAttributeDescriptions())
				{
					if (AttrDesc.GetAttributeId() < PCGDataCollectionPackingConstants::NUM_RESERVED_ATTRS || Count == 0)
					{
						continue;
					}

					const UPCGMetadata* InputMetadata = Input->ConstMetadata();
					TestNotNull(TEXT("Input metadata"), InputMetadata);
					if (InputMetadata == nullptr)
					{
						return false;
					}

					const FPCGMetadataAttributeBase* Attribute = InputMetadata->GetConstAttribute(AttrDesc.GetAttributeKey().GetIdentifier().Name);
					TestNotNull(TEXT("Reference attribute"), Attribute);
					if (Attribute == nullptr)
					{
						return false;
					}

					const int32 HeaderOffset = (PCGDataCollectionPackingConstants::DATA_COLLECTION_HEADER_SIZE_BYTES +
						PCGDataCollectionPackingConstants::DATA_HEADER_PREAMBLE_SIZE_BYTES + AttrDesc.GetAttributeId() *
						PCGDataCollectionPackingConstants::ATTRIBUTE_HEADER_SIZE_BYTES + sizeof(uint32)) / sizeof(uint32);
					if (!TestTrue(TEXT("Attribute header in bounds"), Packed.IsValidIndex(HeaderOffset)))
					{
						return false;
					}

					const uint32 Address = Packed[HeaderOffset] / sizeof(uint32);
					const int32 Stride = PCGDataDescriptionHelpers::GetAttributeTypeStrideBytes(AttrDesc.GetAttributeKey().GetType()) / sizeof(uint32);
					TArray<uint32> Expected;
					Expected.SetNumZeroed(Count * Stride);
					uint32 ExpectedAddress = 0;
					for (int32 Index = 0; Index < Count; ++Index)
					{
						const PCGMetadataEntryKey Key = Points ? Points->GetConstMetadataEntryValueRange()[Index] : Index;
						TestTrue(TEXT("Reference supports attribute"), PackReferenceValue(Attribute, AttrDesc, Key, Binding->GetStringTable(), Expected, ExpectedAddress));
					}

					if (!TestTrue(TEXT("Packed attribute in bounds"), Address + Expected.Num() <= static_cast<uint32>(Packed.Num())))
					{
						return false;
					}

					TestTrue(*FString::Printf(TEXT("Packed bytes match for %s"), *Attribute->Name.ToString()),
						FMemory::Memcmp(Packed.GetData() + Address, Expected.GetData(), Expected.Num() * sizeof(uint32)) == 0);
				}
			}
		}
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataCollectionPackingNullInputTest, FPCGTestBaseClass, "Plugins.PCG.Compute.Packing.NullInput", PCGTestsCommon::TestFlags)

bool FPCGDataCollectionPackingNullInputTest::RunTest(const FString& Parameters)
{
	// Null inputs may diagnose invalid data, but must not consume a descriptor or change the packed result.
	FEnsureScopeNoBreak NullInputEnsureScope([](const FEnsureHandlerArgs& Args)
	{
		return FPlatformString::Strcmp(Args.Expression, "TaggedInput.Data") == 0;
	});

	for (int32 Representation = 0; Representation < 2; ++Representation)
	{
		FPCGDataCollection Inputs;
		for (int32 Count : {3, 1})
		{
			UPCGBasePointData* Points = Representation == 0 ? static_cast<UPCGBasePointData*>(NewObject<UPCGPointData>()) : NewObject<UPCGPointArrayData>();
			TestNotNull(TEXT("Points"), Points);
			if (Points == nullptr)
			{
				return false;
			}

			Points->SetNumPoints(Count);
			TPCGValueRange<FTransform> Transforms = Points->GetTransformValueRange();
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Transforms[Index] = FTransform(FVector(Count * 10 + Index, 0, 0));
			}

			FPCGTaggedData& Tagged = Inputs.TaggedData.Emplace_GetRef();
			Tagged.Data = Points;
			Tagged.Pin = PCGPinConstants::DefaultInputLabel;
		}

		FPCGContext* Context = new FPCGContext;
		ON_SCOPE_EXIT { FPCGContext::Release(Context); };

		UPCGComputeGraph* Graph = NewObject<UPCGComputeGraph>();
		UPCGDataBinding* Binding = NewObject<UPCGDataBinding>();
		TestNotNull(TEXT("Graph"), Graph);
		TestNotNull(TEXT("Binding"), Binding);
		if (Graph == nullptr || Binding == nullptr)
		{
			return false;
		}

		Binding->Initialize(Graph, Context);
		Binding->GetInputDataCollectionMutable() = Inputs;
		Binding->InitializeTables(Context);
		TSharedPtr<FPCGDataCollectionDesc> CollectionDesc = FPCGDataCollectionDesc::MakeShared();
		TestNotNull(TEXT("Description"), CollectionDesc.Get());
		if (CollectionDesc == nullptr)
		{
			return false;
		}

		for (const FPCGTaggedData& Tagged : Inputs.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
		{
			CollectionDesc->GetDataDescriptionsMutable().Emplace(Tagged, Binding);
		}

		TArray<uint32> Expected;
		// The allocated buffer includes unused trailing space; initialize it identically for the byte comparison.
		Expected.SetNumZeroed(PCGDataCollectionPackingHelpers::ComputePackedSizeBytes(CollectionDesc) / sizeof(uint32));
		PCGDataCollectionPackingHelpers::PackDataCollection(Inputs, CollectionDesc, PCGPinConstants::DefaultInputLabel, Binding, Expected);
		if (!TestTrue(TEXT("Baseline packing produced data"), !Expected.IsEmpty()))
		{
			return false;
		}

		// Exercise the bounds failure first, before a shifted write could corrupt another input's payload.
		for (int32 NullIndex : {2, 0, 1})
		{
			AddInfo(FString::Printf(TEXT("Representation=%d NullIndex=%d"), Representation, NullIndex));
			FPCGDataCollection InputsWithNull = Inputs;
			FPCGTaggedData NullInput;
			NullInput.Pin = PCGPinConstants::DefaultInputLabel;
			InputsWithNull.TaggedData.Insert(NullInput, NullIndex);

			TArray<uint32> Packed;
			Packed.SetNumZeroed(Expected.Num());
			PCGDataCollectionPackingHelpers::PackDataCollection(InputsWithNull, CollectionDesc, NullInput.Pin, Binding, Packed);
			TestTrue(TEXT("Null input preserves packed data and descriptor order"), Packed == Expected);
		}
	}

	return true;
}

#endif // WITH_EDITOR

// Copyright Epic Games, Inc. All Rights Reserved.

#include "GaussianSplat.h"
#include "GaussianSplatCommon.h"
#include "GaussianSplatBuilder.h"
#include "GaussianSplatRenderResource.h"

#include "EditorFramework/AssetImportData.h"
#include "Hash/Blake3.h"
#include "Misc/AxisDisplayInfo.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

#if WITH_EDITORONLY_DATA
#include "DerivedDataCacheInterface.h"
#endif

// Key for the gaussian derived data
#define NIAGARAGAUSSIANSPLAT_DERIVED_DATA_VERSION TEXT("77CCBCA2E0FCC049AD97923038FD0A67")

namespace GaussianSplatPrivate
{
	struct GaussianSplatResourceDeletor
	{
		void operator()(FGaussianSplatRenderResource* ObjectToDelete) const
		{
			if (IsInRenderingThread())
			{
				ObjectToDelete->ReleaseResource();
				delete ObjectToDelete;
			}
			else
			{
				ENQUEUE_RENDER_COMMAND(DeleteResource)
				(
					[ObjectToDelete](FRHICommandList&)
					{
						ObjectToDelete->ReleaseResource();
						delete ObjectToDelete;
					}
				);
			}
		}
	};
}

void UGaussianSplat::PostInitProperties()
{
#if WITH_EDITORONLY_DATA
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		AssetImportData = NewObject<UAssetImportData>(this, TEXT("AssetImportData"));
	}

	EditorDataStruct.InitializeAs<FGaussianSplatFormatFloat>();
#endif

	Super::PostInitProperties();
}

void UGaussianSplat::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	// Serialize for targets that include editor data
#if WITH_EDITORONLY_DATA
	if (Ar.IsFilterEditorOnly() == false)
	{
		FGaussianSplatFormatFloat& EditorData = GetEditorData();
		EditorData.Serialize(Ar, NumSplats, GetSHDimension());

		CacheDerivedData();
	}
#endif

	// Serialize for targets that do not include editor data
	if (Ar.IsFilterEditorOnly())
	{
		// ConstCast as FSharedPtr does not provide a none const version
		TObjectPtr<UScriptStruct> RuntimeStructType = RuntimeDataStruct.IsValid() ? const_cast<UScriptStruct*>(RuntimeDataStruct.GetScriptStruct()) : nullptr;
		Ar << RuntimeStructType;

		check(RuntimeStructType);

		if (Ar.IsLoading())
		{
			RuntimeDataStruct.InitializeAs(RuntimeStructType, nullptr);
		}
		RuntimeDataStruct.Get<FGaussianSplatFormat>().Serialize(Ar, NumSplats, GetSHDimension());
	}
}

#if WITH_EDITORONLY_DATA
void UGaussianSplat::AppendToClassSchema(FAppendToClassSchemaContext& Context)
{
	Super::AppendToClassSchema(Context);

	Context.Update(NIAGARAGAUSSIANSPLAT_DERIVED_DATA_VERSION, FCString::Strlen(NIAGARAGAUSSIANSPLAT_DERIVED_DATA_VERSION));
}

void UGaussianSplat::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	if (AssetImportData)
	{
		Context.AddTag(FAssetRegistryTag(SourceFileTagName(), AssetImportData->GetSourceData().ToJson(), FAssetRegistryTag::TT_Hidden));
	}

	Context.AddTag(FAssetRegistryTag(TEXT("NumSplats"), FString::FromInt(GetNumSplats()), FAssetRegistryTag::TT_Numerical));
	Context.AddTag(FAssetRegistryTag(TEXT("SHDegree"), FString::FromInt(GetSHDegree()), FAssetRegistryTag::TT_Numerical));
	//Context.AddTag(FAssetRegistryTag(TEXT("MemoryUsage"), FString::FromInt(float(GetRawMemoryUsage()) / (1024.0f * 1024.0f)), FAssetRegistryTag::TT_Numerical));

	if (Bounds.IsValid)
	{
		Context.AddTag(FAssetRegistryTag(TEXT("Dimensions"), AxisDisplayInfo::FormatSpatialExtent(FVector(Bounds.GetSize())), FAssetRegistryTag::TT_Dimensional));
	}

	Super::GetAssetRegistryTags(Context);
}
#endif
#if WITH_EDITOR
void UGaussianSplat::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.Property ? PropertyChangedEvent.Property->GetFName() : NAME_None;
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UGaussianSplat, bUseQuantizedFormat))
	{
		CacheDerivedData();
		Resource = nullptr;
		GetOnDataChanged().Broadcast(this);
	}
}
#endif

void UGaussianSplat::BeginDestroy()
{
	if (Resource.IsValid())
	{
		BeginReleaseResource(Resource.Get());
		ReleaseResourcesFence.BeginFence();
	}

	Super::BeginDestroy();
}

bool UGaussianSplat::IsReadyForFinishDestroy()
{
	return Super::IsReadyForFinishDestroy() && ReleaseResourcesFence.IsFenceComplete();
}

void UGaussianSplat::FinishDestroy()
{
	Resource = nullptr;
	Super::FinishDestroy();
}

#if WITH_EDITORONLY_DATA
uint64 UGaussianSplat::GetRawMemoryUsage() const
{
	const FGaussianSplatFormatFloat& EditorData = GetEditorData();
	return EditorData.BaseData.GetAllocatedSize() + EditorData.SHData.GetAllocatedSize();
}
#endif

uint64 UGaussianSplat::GetRuntimeMemoryUsage() const
{
	FGaussianSplatFormat* FormatData = RuntimeDataStruct.GetPtr<FGaussianSplatFormat>();
	return FormatData ? FormatData->CalculateMemoryUsage() : 0;
}

int32 UGaussianSplat::GetSHDimension() const
{
	return GaussianSplatCommon::GetSHDimension(SHDegree);
}

TSharedPtr<FGaussianSplatRenderResource> UGaussianSplat::GetResource() const
{
	using namespace GaussianSplatPrivate;

	check(IsInGameThread());

	if (Resource == nullptr && RuntimeDataStruct.IsValid())
	{
		Resource = MakeShareable(new FGaussianSplatRenderResource(Bounds, NumSplats, SHDegree, SHCoordinateSpace, RuntimeDataStruct), GaussianSplatResourceDeletor());
		BeginInitResource(Resource.Get());
	}
	return Resource;
}

#if WITH_EDITORONLY_DATA
void UGaussianSplat::SetData(FGaussianSplatBuilder& InBuilder)
{
	Modify();
	MarkPackageDirty();

	FGaussianSplatFormatFloat& EditorData = GetEditorData();
	if (InBuilder.IsValid())
	{
		NumSplats			= InBuilder.GetNumSplats();
		SHDegree			= InBuilder.SHDegree;
		SHCoordinateSpace	= InBuilder.CoordinateSpace;
		Bounds				= InBuilder.Bounds;
		EditorData.BaseData	= MoveTemp(InBuilder.BaseData);
		EditorData.SHData	= MoveTemp(InBuilder.SHData);
	}
	else
	{
		NumSplats			= 0;
		SHDegree			= 0;
		SHCoordinateSpace	= EGaussianSplatCoordinateSpace::LH_FRU;
		Bounds				= FBox3f(EForceInit::ForceInit);
		EditorData.BaseData.Empty();
		EditorData.SHData.Empty();
	}

	CacheDerivedData();

	Resource = nullptr;
	GetOnDataChanged().Broadcast(this);
}

void UGaussianSplat::SetUseQuantizedFormat(bool bValue)
{
	if (bUseQuantizedFormat == bValue)
	{
		return;
	}
	Modify();
	MarkPackageDirty();
	bUseQuantizedFormat = bValue;
	CacheDerivedData();
	Resource = nullptr;
	GetOnDataChanged().Broadcast(this);
}

UGaussianSplat::FOnDataChanged& UGaussianSplat::GetOnDataChanged()
{
	static FOnDataChanged OnDataChanged;
	return OnDataChanged;
}

FString UGaussianSplat::BuildDerivedDataKey() const
{
	FString KeySuffix;

	// Append basic information
	KeySuffix.AppendInt(NumSplats);
	KeySuffix.AppendInt(SHDegree);
	KeySuffix.Append(FGaussianSplatFormatQuantized::StaticStruct()->GetFullName());

	// Hash the rest of the information
	//-TODO: Not including the bounds, if everything else is the same I don't think we need to include it
	{
		const FGaussianSplatFormatFloat& EditorData = GetEditorData();

		FBlake3 Hasher;
		Hasher.Update(MakeMemoryView(EditorData.BaseData));
		Hasher.Update(MakeMemoryView(EditorData.SHData));
		const FBlake3Hash SourceHash = Hasher.Finalize();
		KeySuffix.Append(LexToString(SourceHash));
	}

	return FDerivedDataCacheInterface::BuildCacheKey(TEXT("GaussianSplat"), NIAGARAGAUSSIANSPLAT_DERIVED_DATA_VERSION, *KeySuffix);
}

void UGaussianSplat::BuildDerivedData()
{
	RuntimeDataStruct.InitializeAs(FGaussianSplatFormatQuantized::StaticStruct(), nullptr);
	RuntimeDataStruct.Get<FGaussianSplatFormatQuantized>().Build(GetEditorData(), NumSplats, GetSHDimension());
}

void UGaussianSplat::CacheDerivedData()
{
	RuntimeDataStruct = EditorDataStruct;

	// If we generate derived data load / generate it
	if (bUseQuantizedFormat)
	{
		const FString DerivedDataKey = BuildDerivedDataKey();

		TArray<uint8> DerivedDataBytes;
		if (GetDerivedDataCacheRef().GetSynchronous(*DerivedDataKey, DerivedDataBytes, GetPathName()))
		{
			// We only store the compressed format right now
			FMemoryReader Reader(DerivedDataBytes);
			//FName FormatName;
			//FormatName << Reader;

			RuntimeDataStruct.InitializeAs(FGaussianSplatFormatQuantized::StaticStruct(), nullptr);
			RuntimeDataStruct.Get<FGaussianSplatFormat>().DerivedDataRead(Reader);
		}
		else
		{
			// Need to build the derived data
			BuildDerivedData();

			FMemoryWriter Writer(DerivedDataBytes);
			RuntimeDataStruct.Get<FGaussianSplatFormat>().DerivedDataWrite(Writer);
			GetDerivedDataCacheRef().Put(*DerivedDataKey, DerivedDataBytes, GetPathName());
		}
	}
}
#endif //WITH_EDITORONLY_DATA

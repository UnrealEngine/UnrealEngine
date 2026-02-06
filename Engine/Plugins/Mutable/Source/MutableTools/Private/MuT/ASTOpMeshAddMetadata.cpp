// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuT/ASTOpMeshAddMetadata.h"

#include "MuT/ASTOpMeshMorph.h"
#include "HAL/PlatformMath.h"
#include "MuR/Model.h"
#include "MuR/RefCounted.h"
#include "MuR/Types.h"


namespace UE::Mutable::Private
{

	ASTOpMeshAddMetadata::ASTOpMeshAddMetadata()
		: Source(this)
	{
	}


	ASTOpMeshAddMetadata::~ASTOpMeshAddMetadata()
	{
		// Explicit call needed to avoid recursive destruction
		ASTOp::RemoveChildren();
	}


	bool ASTOpMeshAddMetadata::IsEqual(const ASTOp& OtherUntyped) const
	{
		if (OtherUntyped.GetOpType() == GetOpType())
		{
			const ASTOpMeshAddMetadata* Other = static_cast<const ASTOpMeshAddMetadata*>(&OtherUntyped);
			return
				Source == Other->Source &&
				Tags == Other->Tags &&
				ResourceIds == Other->ResourceIds &&
				SkeletonId == Other->SkeletonId &&
				BonePosePriority == Other->BonePosePriority &&
				SocketPriority == Other->SocketPriority &&
				Sockets == Other->Sockets && 
				PhysicsAssetId == Other->PhysicsAssetId &&
				AdditionalPhysicsAssetIds == Other->AdditionalPhysicsAssetIds &&
				RealTimeMorphNames == Other->RealTimeMorphNames;
		}

		return false;
	}


	UE::Mutable::Private::Ptr<ASTOp> ASTOpMeshAddMetadata::Clone(MapChildFuncRef MapChild) const
	{
		Ptr<ASTOpMeshAddMetadata> NewOp = new ASTOpMeshAddMetadata();
		NewOp->Source = MapChild(Source.child());
		NewOp->SkeletonId = SkeletonId;
		NewOp->Tags = Tags;
		NewOp->ResourceIds = ResourceIds;
		NewOp->BonePosePriority = BonePosePriority;
		NewOp->SocketPriority = SocketPriority;
		NewOp->Sockets = Sockets;
		NewOp->PhysicsAssetId = PhysicsAssetId;
		NewOp->AdditionalPhysicsAssetIds = AdditionalPhysicsAssetIds;
		NewOp->RealTimeMorphNames = RealTimeMorphNames;
		return NewOp;
	}


	void ASTOpMeshAddMetadata::ForEachChild(const TFunctionRef<void(ASTChild&)> Func)
	{
		Func(Source);
	}


	uint32 ASTOpMeshAddMetadata::Hash() const
	{
		uint32 Result = GetTypeHash(GetOpType());

		Result = HashCombineFast(Result, GetTypeHash(Source));

		return Result;
	}


	void ASTOpMeshAddMetadata::Link(FProgram& Program, FLinkerOptions*)
	{
		// Already linked?
		if (!linkedAddress)
		{
			linkedAddress = (OP::ADDRESS)Program.OpAddress.Num();
	
			OP::MeshAddMetadataArgs Args;
			FMemory::Memzero(Args);
		
			Args.Source = Source ? Source->linkedAddress : 0;
			
			using OpEnumFlags = OP::MeshAddMetadataArgs::EnumFlags;

			Args.Flags = OpEnumFlags::None;
			
			if (Tags.Num())
			{
				EnumAddFlags(Args.Flags, OpEnumFlags::HasTags);

				if (Tags.Num() > 1)
				{
					EnumAddFlags(Args.Flags, OpEnumFlags::IsTagList);
					Args.Tags.ListAddress = Program.AddConstant(Tags);
				}
				else
				{
					Args.Tags.StringAddress = Program.AddConstant(Tags[0]);
				}
			}

			if (ResourceIds.Num())
			{
				EnumAddFlags(Args.Flags, OpEnumFlags::HasResources);

				if (ResourceIds.Num() > 1)
				{
					EnumAddFlags(Args.Flags, OpEnumFlags::IsResourceList);
					Args.ResourceIds.ListAddress = Program.AddConstant(ResourceIds);
				}
				else
				{
					Args.ResourceIds.ResourceId = ResourceIds[0];
				}
			}

			if (RealTimeMorphNames.Num())
			{
				EnumAddFlags(Args.Flags, OpEnumFlags::HasRealTimeMorphNames);

				if (RealTimeMorphNames.Num() > 1)
				{
					EnumAddFlags(Args.Flags, OpEnumFlags::IsRealTimeMorphNamesList);
					Args.RealTimeMorphNames.ListAddress = Program.AddConstant(RealTimeMorphNames);
				}
				else
				{
					Args.RealTimeMorphNames.StringAddress = Program.AddConstant(RealTimeMorphNames[0]);
				}
			}

			Args.SkeletonId = SkeletonId;
			Args.BonePosePriority = BonePosePriority;
			Args.SocketPriority = SocketPriority;

			if (Sockets.Num())
			{
				EnumAddFlags(Args.Flags, OpEnumFlags::HasSockets);

				if (Sockets.Num() > 1)
				{
					EnumAddFlags(Args.Flags, OpEnumFlags::IsSocketsList);
					Args.Sockets.ListAddress = Program.AddConstant(Sockets);
				}
				else
				{
					Args.Sockets.SocketId = Program.AddConstant(Sockets[0]);
				}
			}

			Args.PhysicsAssetId = PhysicsAssetId;

			if (AdditionalPhysicsAssetIds.Num())
			{
				EnumAddFlags(Args.Flags, OpEnumFlags::HasAdditionalPhysicsAsset);
				if (AdditionalPhysicsAssetIds.Num() > 1)
				{
					EnumAddFlags(Args.Flags, OpEnumFlags::IsAdditionalPhysicsAssetList);
					Args.AdditionalPhysicsAssetsIds.ListAddress = Program.AddConstant(AdditionalPhysicsAssetIds);
				}
				else
				{
					Args.AdditionalPhysicsAssetsIds.PassthroughID = AdditionalPhysicsAssetIds[0];
				}
			}

			Program.OpAddress.Add((uint32)Program.ByteCode.Num());
			AppendCode(Program.ByteCode, EOpType::ME_ADDMETADATA);
			AppendCode(Program.ByteCode, Args);
		}
	}


	FSourceDataDescriptor ASTOpMeshAddMetadata::GetSourceDataDescriptor(FGetSourceDataDescriptorContext* Context) const
	{
		if (Source)
		{
			return Source->GetSourceDataDescriptor(Context);
		}

		return {};
	}

}

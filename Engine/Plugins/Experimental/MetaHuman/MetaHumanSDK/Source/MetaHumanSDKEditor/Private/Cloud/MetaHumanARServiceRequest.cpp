// Copyright Epic Games, Inc. All Rights Reserved.
#include "Cloud/MetaHumanARServiceRequest.h"
#include "Cloud/MetaHumanCloudServicesSettings.h"
#include "Cloud/MetaHumanZlib.h"
#include "JsonDomBuilder.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Logging/StructuredLog.h"
#include "DNAUtils.h"
#include "DNACommon.h"
#include "DNAReader.h"

#define METAHUMAN_CLOUD_AR_PROTOBUF 1

#if METAHUMAN_CLOUD_AR_PROTOBUF
THIRD_PARTY_INCLUDES_START
#pragma warning(disable:4068)
#pragma pvs(push)
#pragma pvs(disable: 590)
#pragma pvs(disable: 568)
#include "Proto/metahuman_service_api.pb.cc.inc"
#pragma pvs(pop)
THIRD_PARTY_INCLUDES_END
#endif 

DEFINE_LOG_CATEGORY_STATIC(LogAutorigServiceRequest, Log, All)

namespace UE::MetaHuman
{
	/** Number of vertices of the face mesh on the LOD0. */
	static const int32 FaceMeshVertexCount = 24049;
	/** Number of vertices of the eye mesh on the LOD0. */
	static const int32 EyeMeshVertexCount = 770;

	void FAutoRigServiceRequest::RequestSolveAsync()
	{
		ExecuteRequestAsync(nullptr);
	}

	TSharedRef<FAutoRigServiceRequest> FAutoRigServiceRequest::CreateRequest(const FTargetSolveParameters& InSolveParams)
	{
		TSharedRef<FAutoRigServiceRequest> Request = MakeShared<FAutoRigServiceRequest>();
		Request->SolveParameters = InSolveParams;
		return Request;
	}

	bool FAutoRigServiceRequest::DoBuildRequest(TSharedRef<IHttpRequest> HttpRequest, FRequestContextBasePtr Context)
	{
		const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();		
		HttpRequest->SetVerb("POST");
		HttpRequest->SetURL(Settings->AutorigServiceUrl);
		
#if METAHUMAN_CLOUD_AR_PROTOBUF
		// ================================================================================= Protobuf
		const auto FillProtoMesh = [](metahuman_service_api::Mesh* Mesh, const TArray<FVector>& SourceArray) -> bool
			{
				for (const FVector& Vector : SourceArray)
				{
					if (FMath::IsFinite(Vector.X) && FMath::IsFinite(Vector.Y) && FMath::IsFinite(Vector.Z))
					{
						metahuman_service_api::Vertex* vertex = Mesh->add_vertices();
						vertex->set_x(Vector.X);
						vertex->set_y(Vector.Y);
						vertex->set_z(Vector.Z);
					}
					else
					{
						UE_LOGFMT(LogAutorigServiceRequest, Warning, "Invalid FVector input to autorigger");
						return false;
					}
				}
				return true;
			};

		// build Protobuf message
		{
#define MH_ARS_ALLOCATE_MESSAGE(Type, Name)\
	metahuman_service_api::Type * Name = new metahuman_service_api::Type

			MH_ARS_ALLOCATE_MESSAGE(Head, Head);
			MH_ARS_ALLOCATE_MESSAGE(Mesh, Face);
			FillProtoMesh(Face, SolveParameters.ConformedFaceVertices);
			Head->set_allocated_face(Face);

			MH_ARS_ALLOCATE_MESSAGE(Eyes, Eyes);
			MH_ARS_ALLOCATE_MESSAGE(Mesh, LeftEye);
			FillProtoMesh(LeftEye, SolveParameters.ConformedLeftEyeVertices);
			MH_ARS_ALLOCATE_MESSAGE(Mesh, RightEye);
			FillProtoMesh(RightEye, SolveParameters.ConformedRightEyeVertices);
			MH_ARS_ALLOCATE_MESSAGE(Mesh, Shell);
			FillProtoMesh(Shell, SolveParameters.ConformedEyeShellVertices);
			MH_ARS_ALLOCATE_MESSAGE(Mesh, Lashes);
			FillProtoMesh(Lashes, SolveParameters.ConformedEyeLashesVertices);
			MH_ARS_ALLOCATE_MESSAGE(Mesh, Edge);
			FillProtoMesh(Edge, SolveParameters.ConformedEyeEdgeVertices);
			Eyes->set_allocated_edge(Edge);
			Eyes->set_allocated_left(LeftEye);
			Eyes->set_allocated_right(RightEye);
			Eyes->set_allocated_lashes(Lashes);
			Eyes->set_allocated_shell(Shell);
			Head->set_allocated_eyes(Eyes);

			MH_ARS_ALLOCATE_MESSAGE(Mesh, Teeth);
			FillProtoMesh(Teeth, SolveParameters.ConformedTeethVertices);
			Head->set_allocated_teeth(Teeth);

			MH_ARS_ALLOCATE_MESSAGE(Mesh, Cartilage);
			FillProtoMesh(Cartilage, SolveParameters.ConformedCartilageVertices);
			Head->set_allocated_cartilage(Cartilage);

			metahuman_service_api::AutorigRequest ProtoRequest;
			ProtoRequest.set_allocated_head(Head);
			ProtoRequest.set_high_frequency_index(SolveParameters.HighFrequency);
			ProtoRequest.set_to_target_scale(SolveParameters.Scale);

			if (SolveParameters.BindPose.Num() && SolveParameters.Coefficients.Num())
			{
				MH_ARS_ALLOCATE_MESSAGE(Parameters, Parameters);
				*Parameters->mutable_bind_pose() = { SolveParameters.BindPose.GetData(), SolveParameters.BindPose.GetData() + SolveParameters.BindPose.Num() };
				*Parameters->mutable_solver_coefficients() = { SolveParameters.Coefficients.GetData(), SolveParameters.Coefficients.GetData() + SolveParameters.Coefficients.Num() };
				Parameters->set_model_id(TCHAR_TO_UTF8(*SolveParameters.ModelIdentifier));
				ProtoRequest.set_allocated_parameters(Parameters);
			}

			MH_ARS_ALLOCATE_MESSAGE(Quality, Quality);
			switch (SolveParameters.RigType)
			{
			case ERigType::JointsAndBlendshapes:
				Quality->set_rig_type(metahuman_service_api::RIG_TYPE_JOINTS_AND_BLENDSHAPES);
				break;
			case ERigType::JointsOnly:
			default:
				Quality->set_rig_type(metahuman_service_api::RIG_TYPE_JOINTS_ONLY);
				break;
			}
			switch (SolveParameters.RigRefinementLevel)
			{
			case ERigRefinementLevel::Medium:
				Quality->set_refinement_level(metahuman_service_api::REFINEMENT_LEVEL_MEDIUM);
				break;
			case ERigRefinementLevel::None:
			default:
				Quality->set_refinement_level(metahuman_service_api::REFINEMENT_LEVEL_NONE);
				break;
			}
			ProtoRequest.set_allocated_quality(Quality);
			
			const size_t SizeOfProtoRequest = ProtoRequest.ByteSizeLong();
			TArray<uint8> ProtoRequestData;
			ProtoRequestData.SetNumUninitialized(SizeOfProtoRequest);
			ProtoRequest.SerializeToArray(ProtoRequestData.GetData(), SizeOfProtoRequest);

			HttpRequest->SetHeader("Content-Type", TEXT("application/octet-stream"));
			HttpRequest->SetContent(MoveTemp(ProtoRequestData));
		}

#else // ================================================================================= JSON

		HttpRequest->SetHeader("Content-Type", TEXT("application/json"));

		const auto FillJsonArray = [](FJsonDomBuilder::FArray& OutJsonArray, const TArray<FVector>& SourceArray) -> bool
			{
				for (const FVector& Vector : SourceArray)
				{
					if (FMath::IsFinite(Vector.X) && FMath::IsFinite(Vector.Y) && FMath::IsFinite(Vector.Z))
					{
						FJsonDomBuilder::FArray VertexJson;
						VertexJson.Add(Vector.X);
						VertexJson.Add(Vector.Y);
						VertexJson.Add(Vector.Z);
						OutJsonArray.Add(VertexJson);
					}
					else
					{
						UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "Invalid FVector input to autorigger");
						return false;
					}
				}
				return true;
			};

		const auto FillJsonArrayVector = [](FJsonDomBuilder::FArray & OutJsonArray, const TArray<float>&SourceArray) -> bool
			{
				for (const float Value : SourceArray)
				{
					if (FMath::IsFinite(Value))
					{
						OutJsonArray.Add(Value);
					}
					else
					{
						UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "Invalid float input to autorigger");
						return false;
					}
				}
				return true;
			};

		FJsonDomBuilder::FObject Payload;
		FJsonDomBuilder::FObject HeadJson;
		FJsonDomBuilder::FArray HeadVerticesJson;
		if (!FillJsonArray(HeadVerticesJson, SolveParameters.ConformedFaceVertices))
		{
			UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "invalid data in Head vertices");
			return false;
		}
		HeadJson.Set(TEXT("face"), HeadVerticesJson);

		FJsonDomBuilder::FObject EyeJson;
		{
			FJsonDomBuilder::FArray LeftEyeVerticesJson;
			if(!FillJsonArray(LeftEyeVerticesJson, SolveParameters.ConformedLeftEyeVertices))
			{
				UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "invalid data in Left Eye vertices");
				return false;
			}
			EyeJson.Set(TEXT("left"), LeftEyeVerticesJson);
		}
		{
			FJsonDomBuilder::FArray RightEyeVerticesJson;
			if(!FillJsonArray(RightEyeVerticesJson, SolveParameters.ConformedRightEyeVertices))
			{
				UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "invalid data in Right Eye vertices");
				return false;
			}
			EyeJson.Set(TEXT("right"), RightEyeVerticesJson);
		}
		{
			FJsonDomBuilder::FArray EyeEdgeVerticesJson;
			if(!FillJsonArray(EyeEdgeVerticesJson, SolveParameters.ConformedEyeEdgeVertices))
			{
				UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "invalid data in Eye Edge vertices");
				return false;
			}
			EyeJson.Set(TEXT("edge"), EyeEdgeVerticesJson);
		}

		{
			FJsonDomBuilder::FArray EyeShellVerticesJson;
			if(!FillJsonArray(EyeShellVerticesJson, SolveParameters.ConformedEyeShellVertices))
			{
				UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "invalid data in Eye Shell vertices");
				return false;
			}
			EyeJson.Set(TEXT("shell"), EyeShellVerticesJson);
		}

		{
			FJsonDomBuilder::FArray EyeLashesVerticesJson;
			if(!FillJsonArray(EyeLashesVerticesJson, SolveParameters.ConformedEyeLashesVertices))
			{
				UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "invalid data in Eyelashes vertices");
				return false;
			}
			EyeJson.Set(TEXT("lashes"), EyeLashesVerticesJson);
		}
		HeadJson.Set(TEXT("eyes"), EyeJson);

		FJsonDomBuilder::FArray TeethVerticesJson;
		if(!FillJsonArray(TeethVerticesJson, SolveParameters.ConformedTeethVertices))
		{
			UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "invalid data in Teeth vertices");
			return false;
		}
		HeadJson.Set(TEXT("teeth"), TeethVerticesJson);

		FJsonDomBuilder::FArray CartilageVerticesJson;
		if(!FillJsonArray(CartilageVerticesJson, SolveParameters.ConformedCartilageVertices))
		{
			UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "invalid data in Cartilage vertices");
			return false;
		}
		HeadJson.Set(TEXT("cartilage"), CartilageVerticesJson);

		FJsonDomBuilder::FArray SalivaVerticesJson;
		if(!FillJsonArray(SalivaVerticesJson, SolveParameters.ConformedSalivaVertices))
		{
			UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "invalid data in Saliva vertices");
			return false;
		}
		HeadJson.Set(TEXT("saliva"), SalivaVerticesJson);

		Payload.Set(TEXT("head"), HeadJson);

		if (SolveParameters.BindPose.Num() && SolveParameters.Coefficients.Num())
		{
			FJsonDomBuilder::FObject Parameters;
			FJsonDomBuilder::FArray BindPoseJson;
			if(!FillJsonArrayVector(BindPoseJson, SolveParameters.BindPose))
			{
				UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "invalid data in Bind Pose");
				return false;
			}
			Parameters.Set(TEXT("bindPose"), BindPoseJson);
			FJsonDomBuilder::FArray CoefficientsJson;
			if(!FillJsonArrayVector(CoefficientsJson, SolveParameters.Coefficients))
			{
				UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "invalid data in Coefficients");
				return false;
			}
			Parameters.Set(TEXT("solverCoefficients"), CoefficientsJson);
			Parameters.Set(TEXT("modelId"), SolveParameters.ModelIdentifier);
			Payload.Set(TEXT("parameters"), Parameters);
		}

		Payload.Set(TEXT("highFrequencyId"), SolveParameters.HighFrequency);
		Payload.Set(TEXT("toTargetScale"), SolveParameters.Scale);
		{
			FJsonDomBuilder::FObject Quality;
			switch (SolveParameters.RigType)
			{
			case ERigType::JointsAndBlendshapes:
				Quality.Set(TEXT("rigType"), TEXT("JOINTS_AND_BLENDSHAPES"));
				break;
			case ERigType::JointsOnly:
			default:
				Quality.Set(TEXT("rigType"), TEXT("JOINTS_ONLY"));
				break;
			}
			switch (SolveParameters.RigRefinementLevel)
			{
			case ERigRefinementLevel::Medium:
				Quality.Set(TEXT("refinement"), TEXT("MEDIUM"));
				break;
			case ERigRefinementLevel::None:
			default:
				Quality.Set(TEXT("refinement"), TEXT("NONE"));
				break;
			}			
			Payload.Set(TEXT("quality"), Quality);
		}

		// print to string without any of the extra formatting to save a bit of space
		const FString PayloadString = Payload.ToString<TCondensedJsonPrintPolicy>();

		// we need to convert to utf8 before sending to ensure all service endpoints can handle it
		uint64 Utf8Length = FPlatformString::ConvertedLength<UTF8CHAR>(*PayloadString, PayloadString.Len());
		TArray<uint8> Utf8Buffer;
		Utf8Buffer.SetNumUninitialized(Utf8Length);
		FPlatformString::Convert((UTF8CHAR*)Utf8Buffer.GetData(), Utf8Buffer.Num(), *PayloadString, PayloadString.Len());

		TArray<uint8> DeflatedPayload;
		DeflatedPayload.SetNumUninitialized(Utf8Length);
		if (bool bSuccess = UE::MetaHuman::FZlib::Deflate(DeflatedPayload, Utf8Buffer, UE::MetaHuman::FZlib::Format::WithZlibHeader))
		{
			HttpRequest->SetHeader(TEXT("Content-Encoding"), TEXT("deflate"));
			HttpRequest->SetContent(DeflatedPayload);
		}
		else
		{
			UE_LOGFMTFMT(LogAutorigServiceRequest, Warning, "Failed to compress payload, sending uncompressed");
			HttpRequest->SetContent(Utf8Buffer);
		}
#endif // #if METAHUMAN_CLOUD_AR_PROTOBUF
		return true;
	}

	void FAutoRigServiceRequest::OnRequestCompleted(const TArray<uint8>& Content, FRequestContextBasePtr Context)
	{
		FAutorigResponse Response(Content);
		if (Response.IsValid())
		{
			AutorigRequestCompleteDelegate.ExecuteIfBound(Response);
		}
		else
		{
			UE_LOGFMT(LogAutorigServiceRequest, Error, "Service returned invalid DNA");
			OnRequestFailed(EMetaHumanServiceRequestResult::ServerError, Context);
		}
	}

	// ========================================================================

	bool FAutorigResponse::ReadDna()
	{
		TArray<uint8> PayloadCopy;
		PayloadCopy.SetNumUninitialized(Payload.Num());
		FMemory::Memcpy(PayloadCopy.GetData(), Payload.GetData(), Payload.Num());
		Dna = ReadDNAFromBuffer(&PayloadCopy, EDNADataLayer::All);
		return Dna != nullptr;
	}
}
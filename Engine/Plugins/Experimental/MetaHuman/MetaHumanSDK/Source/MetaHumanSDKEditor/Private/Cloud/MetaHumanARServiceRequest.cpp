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
		HttpRequest->SetURL(Settings->AutorigServiceUrl);
		HttpRequest->SetVerb("POST");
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
						UE_LOGFMT(LogAutorigServiceRequest, Warning, "Invalid FVector input to autorigger");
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
						UE_LOGFMT(LogAutorigServiceRequest, Warning, "Invalid float input to autorigger");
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
			UE_LOGFMT(LogAutorigServiceRequest, Warning, "invalid data in Head vertices");
			return false;
		}
		HeadJson.Set(TEXT("face"), HeadVerticesJson);

		FJsonDomBuilder::FObject EyeJson;
		{
			FJsonDomBuilder::FArray LeftEyeVerticesJson;
			if(!FillJsonArray(LeftEyeVerticesJson, SolveParameters.ConformedLeftEyeVertices))
			{
				UE_LOGFMT(LogAutorigServiceRequest, Warning, "invalid data in Left Eye vertices");
				return false;
			}
			EyeJson.Set(TEXT("left"), LeftEyeVerticesJson);
		}
		{
			FJsonDomBuilder::FArray RightEyeVerticesJson;
			if(!FillJsonArray(RightEyeVerticesJson, SolveParameters.ConformedRightEyeVertices))
			{
				UE_LOGFMT(LogAutorigServiceRequest, Warning, "invalid data in Right Eye vertices");
				return false;
			}
			EyeJson.Set(TEXT("right"), RightEyeVerticesJson);
		}
		{
			FJsonDomBuilder::FArray EyeEdgeVerticesJson;
			if(!FillJsonArray(EyeEdgeVerticesJson, SolveParameters.ConformedEyeEdgeVertices))
			{
				UE_LOGFMT(LogAutorigServiceRequest, Warning, "invalid data in Eye Edge vertices");
				return false;
			}
			EyeJson.Set(TEXT("edge"), EyeEdgeVerticesJson);
		}

		{
			FJsonDomBuilder::FArray EyeShellVerticesJson;
			if(!FillJsonArray(EyeShellVerticesJson, SolveParameters.ConformedEyeShellVertices))
			{
				UE_LOGFMT(LogAutorigServiceRequest, Warning, "invalid data in Eye Shell vertices");
				return false;
			}
			EyeJson.Set(TEXT("shell"), EyeShellVerticesJson);
		}

		{
			FJsonDomBuilder::FArray EyeLashesVerticesJson;
			if(!FillJsonArray(EyeLashesVerticesJson, SolveParameters.ConformedEyeLashesVertices))
			{
				UE_LOGFMT(LogAutorigServiceRequest, Warning, "invalid data in Eyelashes vertices");
				return false;
			}
			EyeJson.Set(TEXT("lashes"), EyeLashesVerticesJson);
		}
		HeadJson.Set(TEXT("eyes"), EyeJson);

		FJsonDomBuilder::FArray TeethVerticesJson;
		if(!FillJsonArray(TeethVerticesJson, SolveParameters.ConformedTeethVertices))
		{
			UE_LOGFMT(LogAutorigServiceRequest, Warning, "invalid data in Teeth vertices");
			return false;
		}
		HeadJson.Set(TEXT("teeth"), TeethVerticesJson);

		FJsonDomBuilder::FArray CartilageVerticesJson;
		if(!FillJsonArray(CartilageVerticesJson, SolveParameters.ConformedCartilageVertices))
		{
			UE_LOGFMT(LogAutorigServiceRequest, Warning, "invalid data in Cartilage vertices");
			return false;
		}
		HeadJson.Set(TEXT("cartilage"), CartilageVerticesJson);

		FJsonDomBuilder::FArray SalivaVerticesJson;
		if(!FillJsonArray(SalivaVerticesJson, SolveParameters.ConformedSalivaVertices))
		{
			UE_LOGFMT(LogAutorigServiceRequest, Warning, "invalid data in Saliva vertices");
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
				UE_LOGFMT(LogAutorigServiceRequest, Warning, "invalid data in Bind Pose");
				return false;
			}
			Parameters.Set(TEXT("bindPose"), BindPoseJson);
			FJsonDomBuilder::FArray CoefficientsJson;
			if(!FillJsonArrayVector(CoefficientsJson, SolveParameters.Coefficients))
			{
				UE_LOGFMT(LogAutorigServiceRequest, Warning, "invalid data in Coefficients");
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

#define METAHUMAN_CLOUD_WITH_ZIP
#ifdef METAHUMAN_CLOUD_WITH_ZIP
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
			UE_LOGFMT(LogAutorigServiceRequest, Warning, "Failed to compress payload, sending uncompressed");
			HttpRequest->SetContent(Utf8Buffer);
		}
#else
		// no compression, just plain JSON
		HttpRequest->SetContentAsString(PayloadString);
#endif

		return true;
	}

	void FAutoRigServiceRequest::OnRequestCompleted(const TArray<uint8>& Content, FRequestContextBasePtr Context)
	{
		(void)Context;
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
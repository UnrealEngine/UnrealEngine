// Copyright Epic Games, Inc. All Rights Reserved.

#include "DNAUtils.h"

#include "CoreMinimal.h"
#include "Misc/FileHelper.h"
#include "HAL/LowLevelMemTracker.h"
#include "DNACommon.h"
#include "DNAAsset.h"
#include "DNA.h"
#include "DNAReaderAdapter.h"
#include "FMemoryResource.h"
#include "LegacyDNAReaderAdapter.h"
#include "RigLogicMemoryStream.h"

#include "riglogic/RigLogic.h"
#include "tdm/TDM.h"

struct UndoRotationTransform
{
	tdm::fvec3 ExtractScaleVector(const tdm::fmat4& TransformationMatrix)
	{
		const tdm::fmat4& M = TransformationMatrix;
		const float SX = tdm::fvec3(M(0, 0), M(0, 1), M(0, 2)).length();
		const float SY = tdm::fvec3(M(1, 0), M(1, 1), M(1, 2)).length();
		const float SZ = tdm::fvec3(M(2, 0), M(2, 1), M(2, 2)).length();
		return {SX, SY, SZ};
	}

	tdm::fmat3 ExtractRotationMatrix(const tdm::fmat4& TransformationMatrix)
	{
		const tdm::fmat4 Scale = tdm::scale(ExtractScaleVector(TransformationMatrix));
		const tdm::fmat4 InverseScale = tdm::inverse(Scale);
		const tdm::fmat3 R = (InverseScale * TransformationMatrix).submat<3, 3>(0, 0);
		return R;
	}

	tdm::fvec3 ExtractTranslationVector(const tdm::fmat4& TransformationMatrix)
	{
		return {TransformationMatrix(3, 0), TransformationMatrix(3, 1), TransformationMatrix(3, 2)};
	}

	tdm::frad3 ExtractRotationVector(const tdm::fmat4& TransformationMatrix)
	{
		const tdm::fmat3 R = ExtractRotationMatrix(TransformationMatrix);
		tdm::rot_sign Positive{ tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive };
		return tdm::impl::mat2euler<float>(R, tdm::rot_seq::xyz, Positive);
	}

	void operator()(const dna::Reader* DNAReader, dna::Writer* DNAWriter, const tdm::fmat4& InverseRotation)
	{
		{
			// Neutral joints
			const dna::RotationUnit RotationUnit = DNAReader->getRotationUnit();
			const dna::RotationSequence RotationSequence = DNAReader->getRotationSequence();
			const dna::RotationSign RotationSigns = DNAReader->getRotationSign();
			const uint16 JointCount = DNAReader->getJointCount();
			TArray<dna::Vector3> JointTranslations;
			TArray<dna::Vector3> JointRotations;
			JointTranslations.Reserve(JointCount);
			JointRotations.Reserve(JointCount);
			for (uint16 JointIndex = 0; JointIndex < JointCount; ++JointIndex)
			{
				const uint16 ParentIndex = DNAReader->getJointParentIndex(JointIndex);
				// Only root joint has been rotated, so we undo the rotation.
				if (JointIndex == ParentIndex)
				{
					const dna::Vector3 NeutralRotation = DNAReader->getNeutralJointRotation(JointIndex);
					const dna::Vector3 NeutralTranslation = DNAReader->getNeutralJointTranslation(JointIndex);
					const auto Angle2Rad = [RotationUnit](float A) { return (RotationUnit == dna::RotationUnit::degrees) ? tdm::frad(tdm::fdeg(A)) : tdm::frad(A); };
					const auto Rad2Angle = [RotationUnit](tdm::frad R) { return (RotationUnit == dna::RotationUnit::degrees) ? tdm::fdeg(R).value : R.value; };
					const auto RotationMatrix = tdm::rotate(Angle2Rad(NeutralRotation.x), Angle2Rad(NeutralRotation.y), Angle2Rad(NeutralRotation.z), RotationSequence, RotationSigns);
					const tdm::fmat4 TranslationMatrix = tdm::translate(tdm::fvec3(NeutralTranslation.x, NeutralTranslation.y, NeutralTranslation.z));
					const tdm::fmat4 TransformMatrix = RotationMatrix * TranslationMatrix * InverseRotation;
					const tdm::fvec3 Translation = ExtractTranslationVector(TransformMatrix);
					const tdm::frad3 Rotation = ExtractRotationVector(TransformMatrix);
					JointTranslations.Add(dna::Vector3(Translation[0], Translation[1], Translation[2]));
					JointRotations.Add(dna::Vector3(Rad2Angle(Rotation[0]), Rad2Angle(Rotation[1]), Rad2Angle(Rotation[2])));
				}
				else
				{
					JointTranslations.Add(DNAReader->getNeutralJointTranslation(JointIndex));
					JointRotations.Add(DNAReader->getNeutralJointRotation(JointIndex));
				}
			}
			DNAWriter->setNeutralJointTranslations(JointTranslations.GetData(), static_cast<uint16>(JointTranslations.Num()));
			DNAWriter->setNeutralJointRotations(JointRotations.GetData(), static_cast<uint16>(JointRotations.Num()));
		}

		// Vertex positions
		for (uint16 MeshIndex = 0; MeshIndex < DNAReader->getMeshCount(); ++MeshIndex)
		{
			const uint32 VertexCount = DNAReader->getVertexPositionCount(MeshIndex);
			dna::ConstArrayView<float> XS = DNAReader->getVertexPositionXs(MeshIndex);
			dna::ConstArrayView<float> YS = DNAReader->getVertexPositionYs(MeshIndex);
			dna::ConstArrayView<float> ZS = DNAReader->getVertexPositionZs(MeshIndex);
			assert((XS.size() == YS.size()) && (YS.size() == ZS.size()));
			TArray<dna::Vector3> Vertices;
			Vertices.Reserve(VertexCount);
			for (uint32 VertexIndex = 0; VertexIndex < VertexCount; ++VertexIndex)
			{
				const tdm::fvec4 Vertex{XS[VertexIndex], YS[VertexIndex], ZS[VertexIndex], 1.0f};
				const tdm::fvec4 RotatedVertex = Vertex * InverseRotation;
				Vertices.Add(dna::Vector3(RotatedVertex[0], RotatedVertex[1], RotatedVertex[2]));
			}
			DNAWriter->setVertexPositions(MeshIndex, Vertices.GetData(), static_cast<uint32>(Vertices.Num()));
		}

		// Blend shape targets
		for (uint16 MeshIndex = 0; MeshIndex < DNAReader->getMeshCount(); ++MeshIndex)
		{
			for (uint16 BlendShapeTargetIndex = 0; BlendShapeTargetIndex < DNAReader->getBlendShapeTargetCount(MeshIndex); ++BlendShapeTargetIndex)
			{
				const uint32 DeltaCount = DNAReader->getBlendShapeTargetDeltaCount(MeshIndex, BlendShapeTargetIndex);
				dna::ConstArrayView<float> XS = DNAReader->getBlendShapeTargetDeltaXs(MeshIndex, BlendShapeTargetIndex);
				dna::ConstArrayView<float> YS = DNAReader->getBlendShapeTargetDeltaYs(MeshIndex, BlendShapeTargetIndex);
				dna::ConstArrayView<float> ZS = DNAReader->getBlendShapeTargetDeltaZs(MeshIndex, BlendShapeTargetIndex);
				assert((XS.size() == YS.size()) && (YS.size() == ZS.size()));
				TArray<dna::Vector3> Deltas;
				Deltas.Reserve(DeltaCount);
				for (uint32 DeltaIndex = 0; DeltaIndex < DeltaCount; ++DeltaIndex)
				{
					const tdm::fvec4 Delta{XS[DeltaIndex], YS[DeltaIndex], ZS[DeltaIndex], 1.0f};
					const tdm::fvec4 RotatedDelta = Delta * InverseRotation;
					Deltas.Add(dna::Vector3(RotatedDelta[0], RotatedDelta[1], RotatedDelta[2]));
				}
				DNAWriter->setBlendShapeTargetDeltas(MeshIndex, BlendShapeTargetIndex, Deltas.GetData(), static_cast<uint32>(Deltas.Num()));
			}
		}
	}
};

dna::DataLayer CalculateDNADataLayerBitmask(EDNADataLayer Layer)
{
	dna::DataLayer mask = static_cast<dna::DataLayer>(Layer);
	if ((Layer & EDNADataLayer::RBFBehavior) == EDNADataLayer::RBFBehavior) {
		mask = mask | dna::DataLayer::JointBehaviorMetadata;
		mask = mask | dna::DataLayer::TwistSwingBehavior;
	}
	return mask;
}

dna::Configuration GetDNAConfiguration(const FDNAConfig& DNAConfig)
{
	dna::Configuration OutConfig;
	OutConfig.coordinateSystemTransformPolicy = static_cast<dna::CoordinateSystemTransformPolicy>(DNAConfig.CoordinateSystemTransformPolicy);
	OutConfig.coordinateSystem.x = static_cast<dna::Direction>(DNAConfig.CoordinateSystem.XAxis);
	OutConfig.coordinateSystem.y = static_cast<dna::Direction>(DNAConfig.CoordinateSystem.YAxis);
	OutConfig.coordinateSystem.z = static_cast<dna::Direction>(DNAConfig.CoordinateSystem.ZAxis);
	OutConfig.layer = CalculateDNADataLayerBitmask(DNAConfig.Layer);
	if (!DNAConfig.ExactLODs.IsEmpty())
	{
		DNAConfig.InternalExactLODs.Empty();
		DNAConfig.InternalExactLODs.Reserve(DNAConfig.ExactLODs.Num());
		Algo::Transform(DNAConfig.ExactLODs, DNAConfig.InternalExactLODs, [](uint8 V) { return uint16(V); });
		OutConfig.lods = dna::ConstArrayView<uint16>(DNAConfig.InternalExactLODs.GetData(), DNAConfig.InternalExactLODs.Num());
	}
	else
	{
		OutConfig.maxLOD = DNAConfig.MaxLOD;
		OutConfig.minLOD = DNAConfig.MinLOD;
	}
	const auto ConvertRotationDir = [](ERotationDirection RotationDir)
	{
		assert(RotationDir != ERotationDirection::None);
		return RotationDir == ERotationDirection::Negative ? dna::RotationDirection::negative : dna::RotationDirection::positive;
	};
	OutConfig.rotationSequence = static_cast<dna::RotationSequence>(DNAConfig.RotationSequence);
	OutConfig.rotationSign = {ConvertRotationDir(DNAConfig.RotationSign.XAxis), ConvertRotationDir(DNAConfig.RotationSign.YAxis), ConvertRotationDir(DNAConfig.RotationSign.ZAxis)};
	return OutConfig;
}

template<typename ReaderWrapper>
static TSharedPtr<IDNAReader> LoadDNAFromStreamImpl(dna::BoundedIOStream* Stream, const FDNAConfig& DNAConfig)
{
	auto DNAStreamReader = dna::makeScoped<dna::BinaryStreamReader>(Stream, GetDNAConfiguration(DNAConfig), FMemoryResource::Instance());
	DNAStreamReader->read();
	if (!dna::Status::isOk())
	{
		UE_LOG(LogDNAReader, Error, TEXT("%s"), ANSI_TO_TCHAR(dna::Status::get().message));
		return nullptr;
	}
	// Handle incorrect Z-Up space Fortnite DNAs. This code will be removed once we are sure all such incorrect DNAs are phased out.
	if (DNAConfig.CoordinateSystemTransformPolicy == ECoordinateSystemTransformPolicy::Transform)
	{
		// Support DNAs that were incorrectly converted into UE space, using DNACalib2::RotateCommand. Instead of change of basis,
		// only root joint, vertices, and blend shape deltas were rotated.
		const FString FNDB("FN");
		const FString FNDB_V2("FN_MH_v2");
		const FString DBName(ANSI_TO_TCHAR(DNAStreamReader->getDBName().data()));
		if (DBName == FNDB || DBName == FNDB_V2)
		{
			FDNAConfig TempDNAConfig = DNAConfig;
			TempDNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Preserve;
			// Reload untouched DNA (since above load transformed coordinate system in-place).
			Stream->seek(0);
			auto OriginalDNA = dna::makeScoped<dna::BinaryStreamReader>(Stream, GetDNAConfiguration(TempDNAConfig), FMemoryResource::Instance());
			OriginalDNA->read();
			const dna::CoordinateSystem FNCSv1(dna::Direction::right, dna::Direction::back, dna::Direction::up);
			const dna::CoordinateSystem FNCSv2(dna::Direction::left, dna::Direction::back, dna::Direction::up);
			const dna::CoordinateSystem CS = OriginalDNA->getCoordinateSystem();
			if (CS == FNCSv1 || CS == FNCSv2)
			{
				// Undo the incorrect rotate transforms (which was the fake coordinate system conversion so far).
				auto MemoryStream = dna::makeScoped<dna::MemoryStream>();
				auto DNAStreamWriter = dna::makeScoped<dna::BinaryStreamWriter>(MemoryStream.get(), FMemoryResource::Instance());
				DNAStreamWriter->setFrom(OriginalDNA.get(), dna::DataLayer::All, dna::UnknownLayerPolicy::Preserve, FMemoryResource::Instance());
				const tdm::rot_seq RotationSequence = OriginalDNA->getRotationSequence();
				const tdm::rot_sign RotationSigns = OriginalDNA->getRotationSign();
				const tdm::fmat4 InverseRotation = tdm::rotate(tdm::frad(tdm::fdeg(-90.0f)), tdm::frad(tdm::fdeg(0.0f)), tdm::frad(tdm::fdeg(0.0f)), RotationSequence, RotationSigns);
				UndoRotationTransform()(OriginalDNA.get(), DNAStreamWriter.get(), InverseRotation);
				dna::CoordinateSystem OriginalCS(dna::Direction::left, dna::Direction::up, dna::Direction::front);
				DNAStreamWriter->setCoordinateSystem(OriginalCS);
				DNAStreamWriter->write();
				MemoryStream->seek(0);
				// Load DNA again with coordinate system conversion enabled since source data is now corrected.
				DNAStreamReader = dna::makeScoped<dna::BinaryStreamReader>(MemoryStream.get(), GetDNAConfiguration(DNAConfig), FMemoryResource::Instance());
				DNAStreamReader->read();
			}
		}
	}

	return MakeShared<ReaderWrapper>(DNAStreamReader.release());
}

TSharedPtr<IDNAReader> LoadDNAFromStream(dna::BoundedIOStream* Stream, const FDNAConfig& DNAConfig)
{
	return LoadDNAFromStreamImpl<FDNAReader<dna::BinaryStreamReader>>(Stream, DNAConfig);
}

TSharedPtr<IDNAReader> ReadDNAFromStream(dna::BoundedIOStream* Stream, const FDNAConfig& DNAConfig)
{
	return LoadDNAFromStreamImpl<FLegacyDNAReader<dna::BinaryStreamReader>>(Stream, DNAConfig);
}

template<typename ReaderWrapper>
static TSharedPtr<IDNAReader> LoadDNAFromFileImpl(const FString& Path, const FDNAConfig& DNAConfig)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
	auto DNAFileStream = dna::makeScoped<dna::MemoryMappedFileStream>(TCHAR_TO_UTF8(*Path), dna::MemoryMappedFileStream::AccessMode::Read, FMemoryResource::Instance());
	return LoadDNAFromStreamImpl<ReaderWrapper>(DNAFileStream.get(), DNAConfig);
}

TSharedPtr<IDNAReader> LoadDNAFromFile(const FString& Path, const FDNAConfig& DNAConfig)
{
	return LoadDNAFromFileImpl<FDNAReader<dna::BinaryStreamReader>>(Path, DNAConfig);
}

template<typename ReaderWrapper>
static TSharedPtr<IDNAReader> LoadDNAFromBufferImpl(TArray<uint8>* DNABuffer, const FDNAConfig& DNAConfig)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
	FRigLogicMemoryStream DNAMemoryStream(DNABuffer);
	return LoadDNAFromStreamImpl<ReaderWrapper>(&DNAMemoryStream, DNAConfig);
}

TSharedPtr<IDNAReader> LoadDNAFromBuffer(TArray<uint8>* DNABuffer, const FDNAConfig& DNAConfig)
{
	return LoadDNAFromBufferImpl<FDNAReader<dna::BinaryStreamReader>>(DNABuffer, DNAConfig);
}

// Deprecated
TSharedPtr<IDNAReader> ReadDNAFromFile(const FString& Path, EDNADataLayer Layer, uint16_t MaxLOD)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
	FDNAConfig DNAConfig;
	DNAConfig.Layer = Layer;
	DNAConfig.MaxLOD = MaxLOD;
	return LoadDNAFromFileImpl<FLegacyDNAReader<dna::BinaryStreamReader>>(Path, DNAConfig);
}

// Deprecated
TSharedPtr<IDNAReader> ReadDNAFromFile(const FString& Path, EDNADataLayer Layer, TArrayView<uint16_t> LODs)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
	FDNAConfig DNAConfig;
	DNAConfig.Layer = Layer;
	DNAConfig.ExactLODs = LODs;
	return LoadDNAFromFileImpl<FLegacyDNAReader<dna::BinaryStreamReader>>(Path, DNAConfig);
}

// Deprecated
TSharedPtr<IDNAReader> ReadDNAFromBuffer(TArray<uint8>* DNABuffer, EDNADataLayer Layer, uint16_t MaxLOD)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
	FDNAConfig DNAConfig;
	DNAConfig.Layer = Layer;
	DNAConfig.MaxLOD = MaxLOD;
	return LoadDNAFromBufferImpl<FLegacyDNAReader<dna::BinaryStreamReader>>(DNABuffer, DNAConfig);
}

// Deprecated
TSharedPtr<IDNAReader> ReadDNAFromBuffer(TArray<uint8>* DNABuffer, EDNADataLayer Layer, TArrayView<uint16_t> LODs)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
	FDNAConfig DNAConfig;
	DNAConfig.Layer = Layer;
	DNAConfig.ExactLODs = LODs;
	return LoadDNAFromBufferImpl<FLegacyDNAReader<dna::BinaryStreamReader>>(DNABuffer, DNAConfig);
}

// Deprecated
TArray<uint8> ReadStreamFromDNA(const IDNAReader* Reader, EDNADataLayer Layer)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
	TArray<uint8> DNABuffer;
	SaveDNAToBuffer(Reader, Layer, DNABuffer);
	return DNABuffer;
}

void SaveDNAToStream(const IDNAReader* Reader, EDNADataLayer Layer, TNotNull<dna::BoundedIOStream*> Stream)
{
	auto DNAStreamWriter = dna::makeScoped<dna::BinaryStreamWriter>(Stream, FMemoryResource::Instance());
	if (Reader != nullptr)
	{
		DNAStreamWriter->setFrom(Reader->Unwrap(), CalculateDNADataLayerBitmask(Layer), dna::UnknownLayerPolicy::Preserve, FMemoryResource::Instance());
	}
	DNAStreamWriter->write();
}

void SaveDNAToBuffer(const IDNAReader* Reader, EDNADataLayer Layer, TArray<uint8>& DNABuffer)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
	FRigLogicMemoryStream DNAMemoryStream(&DNABuffer);
	SaveDNAToStream(Reader, Layer, &DNAMemoryStream);
}

void SaveDNAToFile(const IDNAReader* Reader, EDNADataLayer Layer, const FString& Path)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
	auto DNAFileStream = dna::makeScoped<dna::FileStream>(TCHAR_TO_UTF8(*Path), dna::FileStream::AccessMode::Write, dna::FileStream::OpenMode::Binary, FMemoryResource::Instance());
	SaveDNAToStream(Reader, Layer, DNAFileStream.get());
}

void WriteDNAToFile(const IDNAReader* Reader, EDNADataLayer Layer, const FString& Path)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
	SaveDNAToFile(Reader, Layer, Path);
}

template<typename ReaderWrapper>
static TObjectPtr<class UDNAAsset> LoadDNAAssetFromFileImpl(const FString& InFilePath, UObject* InOuter, EDNADataLayer InLayer)
{
	UDNAAsset* DNAAsset = nullptr;
	TArray<uint8> DNADataAsBuffer;
	if (FFileHelper::LoadFileToArray(DNADataAsBuffer, *InFilePath))
	{
		FDNAConfig DNAConfig;
		DNAConfig.Layer = InLayer;;
		if (TSharedPtr<IDNAReader> DNAReader = LoadDNAFromBufferImpl<ReaderWrapper>(&DNADataAsBuffer, DNAConfig))
		{
			DNAAsset = NewObject<UDNAAsset>(InOuter);
			DNAAsset->SetDNAReader(DNAReader);
		}
	}

	return DNAAsset;
}

TObjectPtr<class UDNA> ReadDNAAssetFromFile(const FString& InFilePath, UObject* InOuter, EDNADataLayer InLayer)
{
	UDNA* DNAAsset = nullptr;
	if (InOuter == nullptr)
	{
		InOuter = GetTransientPackage();
	}

	TArray<uint8> DNADataAsBuffer;
	if (FFileHelper::LoadFileToArray(DNADataAsBuffer, *InFilePath))
	{
		if (TSharedPtr<IDNAReader> DNAReader = ReadDNAFromBuffer(&DNADataAsBuffer, InLayer))
		{
			DNAAsset = NewObject<UDNA>(InOuter);
			DNAAsset->SetDNAReader(DNAReader);
			DNAAsset->ConvertDNAReaderToInitialSource();
		}
	}

	return DNAAsset;
}

TObjectPtr<class UDNAAsset> LoadDNAAssetFromFile(const FString& InFilePath, UObject* InOuter, EDNADataLayer InLayer)
{
	return LoadDNAAssetFromFileImpl<FDNAReader<dna::BinaryStreamReader>>(InFilePath, InOuter, InLayer);
}

TObjectPtr<class UDNAAsset> GetDNAAssetFromFile(const FString& InFilePath, UObject* InOuter, EDNADataLayer InLayer)
{
	TObjectPtr<class UDNAAsset> OutAsset = LoadDNAAssetFromFileImpl<FLegacyDNAReader<dna::BinaryStreamReader>>(InFilePath, InOuter, InLayer);
	OutAsset->ConvertDNAReaderToInitialSource();
	return OutAsset;
}

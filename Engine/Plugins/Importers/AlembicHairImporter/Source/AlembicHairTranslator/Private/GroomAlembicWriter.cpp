// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GroomAlembicWriter.h"

#include "GroomCacheData.h"
#include "GroomSettings.h"
#include "HairAttributes.h"
#include "HairDescription.h"
#include "Math/RotationMatrix.h"
#include "Math/ScaleMatrix.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#include <string>
#include <vector>

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#endif

THIRD_PARTY_INCLUDES_START
#include "Alembic/Abc/OArchive.h"
#include "Alembic/AbcCoreOgawa/All.h"
#include "Alembic/AbcGeom/All.h"
THIRD_PARTY_INCLUDES_END

#if PLATFORM_WINDOWS
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogAlembicHairExporter, Log, All);

namespace GroomAlembicWriterUtils
{
	namespace AbcGeom = Alembic::AbcGeom;
	namespace Abc = Alembic::Abc;

	// Overloaded conversions from Unreal attribute types to their Alembic value equivalents.
	static float ConvertToAbc(const float& InValue)					{ return InValue; }
	static Alembic::Util::int32_t ConvertToAbc(const int32& InValue)	{ return InValue; }
	static std::string ConvertToAbc(const FName& InValue)				{ return std::string(TCHAR_TO_UTF8(*InValue.ToString())); }
	static Imath::V2f ConvertToAbc(const FVector2f& InValue)			{ return Imath::V2f(InValue.X, InValue.Y); }
	static Imath::V3f ConvertToAbc(const FVector3f& InValue)			{ return Imath::V3f(InValue.X, InValue.Y, InValue.Z); }

	static AbcGeom::BasisType MapUeToAlembic(EGroomBasisType InType)
	{
		switch (InType)
		{
		case EGroomBasisType::NoBasis:			return AbcGeom::kNoBasis;
		case EGroomBasisType::BezierBasis:		return AbcGeom::kBezierBasis;
		case EGroomBasisType::BsplineBasis:		return AbcGeom::kBsplineBasis;
		case EGroomBasisType::CatmullromBasis:	return AbcGeom::kCatmullromBasis;
		case EGroomBasisType::HermiteBasis:		return AbcGeom::kHermiteBasis;
		case EGroomBasisType::PowerBasis:		return AbcGeom::kPowerBasis;
		default:								return AbcGeom::kNoBasis;
		}
	}

	static AbcGeom::CurveType MapUeToAlembic(EGroomCurveType InType)
	{
		switch (InType)
		{
		case EGroomCurveType::Cubic:			return AbcGeom::kCubic;
		case EGroomCurveType::Linear:			return AbcGeom::kLinear;
		case EGroomCurveType::VariableOrder:	return AbcGeom::kVariableOrder;
		default:								return AbcGeom::kLinear;
		}
	}

	// Reads an enum-valued strand attribute (stored as the enum's name) from the first strand.
	template <typename EnumType>
	static EnumType ReadStrandEnumAttribute(const FHairDescription& HairDescription, const FName& AttributeName, EnumType DefaultValue)
	{
		TStrandAttributesConstRef<FName> AttributeRef = HairDescription.StrandAttributes().GetAttributesRef<FName>(AttributeName);
		if (!AttributeRef.IsValid() || HairDescription.GetNumStrands() == 0)
		{
			return DefaultValue;
		}

		const UEnum* EnumClass = StaticEnum<EnumType>();
		if (!EnumClass)
		{
			return DefaultValue;
		}

		const int64 Value = EnumClass->GetValueByNameString(AttributeRef[FStrandID(0)].ToString());
		if (Value == INDEX_NONE)
		{
			return DefaultValue;
		}

		return static_cast<EnumType>(Value);
	}

	// Writes a per-strand (uniform-scope) attribute as an arbitrary GeomParam, mirroring the
	// scope conventions the importer expects. UEType is the stored attribute type, AbcParamType
	// is the matching Alembic OTypedGeomParam and AbcArraySampleType its value array sample.
	template <typename UEType, typename AbcParamType, typename AbcArraySampleType>
	static void WriteStrandArbParam(AbcGeom::OCompoundProperty& ArbParams, const FHairDescription& HairDescription, const FName& AttributeName, int32 NumStrands)
	{
		TStrandAttributesConstRef<UEType> AttributeRef = HairDescription.StrandAttributes().GetAttributesRef<UEType>(AttributeName);
		if (!AttributeRef.IsValid())
		{
			return;
		}

		using AbcValueType = decltype(ConvertToAbc(UEType()));
		std::vector<AbcValueType> Values;
		Values.reserve(NumStrands);
		for (int32 StrandIndex = 0; StrandIndex < NumStrands; ++StrandIndex)
		{
			Values.push_back(ConvertToAbc(AttributeRef[FStrandID(StrandIndex)]));
		}

		AbcParamType Param(ArbParams, TCHAR_TO_UTF8(*AttributeName.ToString()), false, AbcGeom::kUniformScope, 1);
		Param.set(typename AbcParamType::Sample(AbcArraySampleType(Values.data(), Values.size()), AbcGeom::kUniformScope));
	}

	// Writes a per-vertex (vertex-scope) attribute as an arbitrary GeomParam.
	template <typename UEType, typename AbcParamType, typename AbcArraySampleType>
	static void WriteVertexArbParam(AbcGeom::OCompoundProperty& ArbParams, const FHairDescription& HairDescription, const FName& AttributeName, int32 NumVertices)
	{
		TVertexAttributesConstRef<UEType> AttributeRef = HairDescription.VertexAttributes().GetAttributesRef<UEType>(AttributeName);
		if (!AttributeRef.IsValid())
		{
			return;
		}

		using AbcValueType = decltype(ConvertToAbc(UEType()));
		std::vector<AbcValueType> Values;
		Values.reserve(NumVertices);
		for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			Values.push_back(ConvertToAbc(AttributeRef[FVertexID(VertexIndex)]));
		}

		AbcParamType Param(ArbParams, TCHAR_TO_UTF8(*AttributeName.ToString()), false, AbcGeom::kVertexScope, 1);
		Param.set(typename AbcParamType::Sample(AbcArraySampleType(Values.data(), Values.size()), AbcGeom::kVertexScope));
	}
}

bool FGroomAlembicWriter::Export(const FHairDescription& HairDescription, const FString& Filename, const FGroomConversionSettings& ConversionSettings)
{
	using namespace GroomAlembicWriterUtils;

	if (!HairDescription.IsValid())
	{
		UE_LOGF(LogAlembicHairExporter, Warning, "Cannot export an invalid hair description to '%ls'.", *Filename);
		return false;
	}

	const int32 NumStrands = HairDescription.GetNumStrands();
	const int32 NumVertices = HairDescription.GetNumVertices();

	// The per-strand vertex counts define the curve topology and are required to export.
	TStrandAttributesConstRef<int32> VertexCountRef = HairDescription.StrandAttributes().GetAttributesRef<int32>(HairAttribute::Strand::VertexCount);
	TVertexAttributesConstRef<FVector3f> PositionRef = HairDescription.VertexAttributes().GetAttributesRef<FVector3f>(HairAttribute::Vertex::Position);
	if (!VertexCountRef.IsValid() || !PositionRef.IsValid())
	{
		UE_LOGF(LogAlembicHairExporter, Warning, "Hair description is missing position or vertex-count attributes; cannot export '%ls'.", *Filename);
		return false;
	}

	// Inverse of the conversion applied on import, so an import/export round-trip is stable.
	const FMatrix ConversionMatrix = FScaleMatrix::Make(ConversionSettings.Scale) * FRotationMatrix::Make(FQuat::MakeFromEuler(ConversionSettings.Rotation));
	const FMatrix InverseMatrix = ConversionMatrix.Inverse();
	const float WidthScale = FMath::Abs(ConversionSettings.Scale.X);
	const float InverseWidthScale = WidthScale > 0.0f ? 1.0f / WidthScale : 1.0f;

	// Positions and per-curve vertex counts.
	std::vector<Imath::V3f> Positions;
	Positions.reserve(NumVertices);
	for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
	{
		const FVector Position = InverseMatrix.TransformPosition(FVector(PositionRef[FVertexID(VertexIndex)]));
		Positions.push_back(Imath::V3f(static_cast<float>(Position.X), static_cast<float>(Position.Y), static_cast<float>(Position.Z)));
	}

	std::vector<Alembic::Util::int32_t> NumVerticesPerCurve;
	NumVerticesPerCurve.reserve(NumStrands);
	int64 TotalCurveVertices = 0;
	for (int32 StrandIndex = 0; StrandIndex < NumStrands; ++StrandIndex)
	{
		const int32 CurveVertexCount = VertexCountRef[FStrandID(StrandIndex)];
		NumVerticesPerCurve.push_back(CurveVertexCount);
		TotalCurveVertices += CurveVertexCount;
	}

	// Alembic OCurves requires the point count to equal the sum of the per-curve vertex counts.
	// The per-strand vertex counts and the positions come from separate attribute sets, so guard
	// against an inconsistent hair description here rather than letting the Alembic sample fail with
	// an opaque error.
	if (TotalCurveVertices != NumVertices)
	{
		UE_LOGF(LogAlembicHairExporter, Warning, "Cannot export '%ls': the sum of per-strand vertex counts (%lld) does not match the number of vertices (%d).", *Filename, TotalCurveVertices, NumVertices);
		return false;
	}

	// Curve/basis type (defaults to a linear curve with no basis, matching a raw strand groom).
	const EGroomCurveType CurveType = ReadStrandEnumAttribute<EGroomCurveType>(HairDescription, HairAttribute::Strand::CurveType, EGroomCurveType::Linear);
	const EGroomBasisType BasisType = ReadStrandEnumAttribute<EGroomBasisType>(HairDescription, HairAttribute::Strand::BasisType, EGroomBasisType::NoBasis);
	const AbcGeom::CurveType AbcCurveType = MapUeToAlembic(CurveType);
	const AbcGeom::BasisType AbcBasisType = MapUeToAlembic(BasisType);

	// Widths: prefer per-vertex, fall back to per-strand (uniform).
	std::vector<float> Widths;
	AbcGeom::GeometryScope WidthScope = AbcGeom::kUnknownScope;
	{
		TVertexAttributesConstRef<float> VertexWidthRef = HairDescription.VertexAttributes().GetAttributesRef<float>(HairAttribute::Vertex::Width);
		TStrandAttributesConstRef<float> StrandWidthRef = HairDescription.StrandAttributes().GetAttributesRef<float>(HairAttribute::Strand::Width);
		if (VertexWidthRef.IsValid())
		{
			WidthScope = AbcGeom::kVertexScope;
			Widths.reserve(NumVertices);
			for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				Widths.push_back(VertexWidthRef[FVertexID(VertexIndex)] * InverseWidthScale);
			}
		}
		else if (StrandWidthRef.IsValid())
		{
			WidthScope = AbcGeom::kUniformScope;
			Widths.reserve(NumStrands);
			for (int32 StrandIndex = 0; StrandIndex < NumStrands; ++StrandIndex)
			{
				Widths.push_back(StrandWidthRef[FStrandID(StrandIndex)] * InverseWidthScale);
			}
		}
	}

	// Root UVs are a per-strand (uniform-scope) attribute in the OCurves schema.
	std::vector<Imath::V2f> RootUVs;
	{
		TStrandAttributesConstRef<FVector2f> RootUVRef = HairDescription.StrandAttributes().GetAttributesRef<FVector2f>(HairAttribute::Strand::RootUV);
		if (RootUVRef.IsValid())
		{
			RootUVs.reserve(NumStrands);
			for (int32 StrandIndex = 0; StrandIndex < NumStrands; ++StrandIndex)
			{
				RootUVs.push_back(ConvertToAbc(RootUVRef[FStrandID(StrandIndex)]));
			}
		}
	}

	// Knots (only meaningful for non-linear bases).
	std::vector<float> Knots;
	if (AbcBasisType != AbcGeom::kNoBasis)
	{
		TStrandAttributesConstRef<TArrayAttribute<float>> KnotsRef = HairDescription.StrandAttributes().GetAttributesRef<TArrayAttribute<float>>(HairAttribute::Strand::Knots);
		if (KnotsRef.IsValid())
		{
			for (int32 StrandIndex = 0; StrandIndex < NumStrands; ++StrandIndex)
			{
				TArrayAttribute<const float> KnotsArray = KnotsRef[FStrandID(StrandIndex)];
				for (int32 KnotIndex = 0; KnotIndex < KnotsArray.Num(); ++KnotIndex)
				{
					Knots.push_back(KnotsArray[KnotIndex]);
				}
			}
		}
	}

	// Build and write the Alembic archive.
	try
	{
		Alembic::Abc::OArchive Archive(Alembic::AbcCoreOgawa::WriteArchive(), TCHAR_TO_UTF8(*Filename));
		AbcGeom::OXform Xform(Archive.getTop(), "groom");
		AbcGeom::OCurves Curves(Xform, "curves");
		AbcGeom::OCurvesSchema& Schema = Curves.getSchema();

		AbcGeom::OFloatGeomParam::Sample WidthSample;
		if (!Widths.empty())
		{
			WidthSample = AbcGeom::OFloatGeomParam::Sample(Abc::FloatArraySample(Widths.data(), Widths.size()), WidthScope);
		}

		AbcGeom::OV2fGeomParam::Sample UVSample;
		if (!RootUVs.empty())
		{
			UVSample = AbcGeom::OV2fGeomParam::Sample(Abc::V2fArraySample(RootUVs.data(), RootUVs.size()), AbcGeom::kUniformScope);
		}

		AbcGeom::OCurvesSchema::Sample Sample(
			Abc::P3fArraySample(Positions.data(), Positions.size()),
			Abc::Int32ArraySample(NumVerticesPerCurve.data(), NumVerticesPerCurve.size()),
			AbcCurveType,
			AbcGeom::kNonPeriodic,
			WidthSample,
			UVSample,
			AbcGeom::ON3fGeomParam::Sample(),
			AbcBasisType);

		if (!Knots.empty())
		{
			Sample.setKnots(Abc::FloatArraySample(Knots.data(), Knots.size()));
		}

		Schema.set(Sample);

		// Export the remaining groom_ attributes as arbitrary GeomParams so they round-trip.
		AbcGeom::OCompoundProperty ArbParams = Schema.getArbGeomParams();

		WriteStrandArbParam<int32, AbcGeom::OInt32GeomParam, Abc::Int32ArraySample>(ArbParams, HairDescription, HairAttribute::Strand::GroupID, NumStrands);
		WriteStrandArbParam<int32, AbcGeom::OInt32GeomParam, Abc::Int32ArraySample>(ArbParams, HairDescription, HairAttribute::Strand::Guide, NumStrands);
		WriteStrandArbParam<int32, AbcGeom::OInt32GeomParam, Abc::Int32ArraySample>(ArbParams, HairDescription, HairAttribute::Strand::ID, NumStrands);
		WriteStrandArbParam<int32, AbcGeom::OInt32GeomParam, Abc::Int32ArraySample>(ArbParams, HairDescription, HairAttribute::Strand::ClumpID, NumStrands);
		WriteStrandArbParam<FName, AbcGeom::OStringGeomParam, Abc::StringArraySample>(ArbParams, HairDescription, HairAttribute::Strand::GroupName, NumStrands);
		WriteStrandArbParam<FName, AbcGeom::OStringGeomParam, Abc::StringArraySample>(ArbParams, HairDescription, HairAttribute::Strand::GroupCardsName, NumStrands);
		WriteStrandArbParam<FVector3f, AbcGeom::OV3fGeomParam, Abc::V3fArraySample>(ArbParams, HairDescription, HairAttribute::Strand::ClosestGuides, NumStrands);
		WriteStrandArbParam<FVector3f, AbcGeom::OV3fGeomParam, Abc::V3fArraySample>(ArbParams, HairDescription, HairAttribute::Strand::GuideWeights, NumStrands);
		// Color and Roughness share the same property name across strand and vertex scope
		// (groom_color / groom_roughness), so each must be written at only one scope to avoid
		// creating a duplicate Alembic property. Vertex scope takes precedence when present.
		const bool bHasVertexColor = HairDescription.VertexAttributes().GetAttributesRef<FVector3f>(HairAttribute::Vertex::Color).IsValid();
		const bool bHasVertexRoughness = HairDescription.VertexAttributes().GetAttributesRef<float>(HairAttribute::Vertex::Roughness).IsValid();

		if (bHasVertexColor)
		{
			WriteVertexArbParam<FVector3f, AbcGeom::OV3fGeomParam, Abc::V3fArraySample>(ArbParams, HairDescription, HairAttribute::Vertex::Color, NumVertices);
		}
		else
		{
			WriteStrandArbParam<FVector3f, AbcGeom::OV3fGeomParam, Abc::V3fArraySample>(ArbParams, HairDescription, HairAttribute::Strand::Color, NumStrands);
		}

		if (bHasVertexRoughness)
		{
			WriteVertexArbParam<float, AbcGeom::OFloatGeomParam, Abc::FloatArraySample>(ArbParams, HairDescription, HairAttribute::Vertex::Roughness, NumVertices);
		}
		else
		{
			WriteStrandArbParam<float, AbcGeom::OFloatGeomParam, Abc::FloatArraySample>(ArbParams, HairDescription, HairAttribute::Strand::Roughness, NumStrands);
		}

		WriteVertexArbParam<float, AbcGeom::OFloatGeomParam, Abc::FloatArraySample>(ArbParams, HairDescription, HairAttribute::Vertex::AO, NumVertices);

		// Groom-scope metadata is written as user properties, matching the 1.3+ import path.
		AbcGeom::OCompoundProperty UserProperties = Schema.getUserProperties();
		TGroomAttributesConstRef<int32> MajorVersionRef = HairDescription.GroomAttributes().GetAttributesRef<int32>(HairAttribute::Groom::MajorVersion);
		TGroomAttributesConstRef<int32> MinorVersionRef = HairDescription.GroomAttributes().GetAttributesRef<int32>(HairAttribute::Groom::MinorVersion);
		TGroomAttributesConstRef<FName> ToolRef = HairDescription.GroomAttributes().GetAttributesRef<FName>(HairAttribute::Groom::Tool);
		if (MajorVersionRef.IsValid())
		{
			Abc::OInt32Property Property(UserProperties, TCHAR_TO_UTF8(*HairAttribute::Groom::MajorVersion.ToString()));
			Property.set(MajorVersionRef[FGroomID(0)]);
		}
		if (MinorVersionRef.IsValid())
		{
			Abc::OInt32Property Property(UserProperties, TCHAR_TO_UTF8(*HairAttribute::Groom::MinorVersion.ToString()));
			Property.set(MinorVersionRef[FGroomID(0)]);
		}
		if (ToolRef.IsValid())
		{
			Abc::OStringProperty Property(UserProperties, TCHAR_TO_UTF8(*HairAttribute::Groom::Tool.ToString()));
			Property.set(std::string(TCHAR_TO_UTF8(*ToolRef[FGroomID(0)].ToString())));
		}
	}
	catch (const std::exception& Exception)
	{
		UE_LOGF(LogAlembicHairExporter, Warning, "Failed to write Alembic file '%ls': %hs", *Filename, Exception.what());
		return false;
	}

	UE_LOGF(LogAlembicHairExporter, Log, "Exported groom to '%ls' (%d strands, %d vertices).", *Filename, NumStrands, NumVertices);
	return true;
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "VisualLogger/VisualLoggerTypes.h"

#if UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_VISUALIZER_TOOL_ENABLED

#include "Math/Box.h"
#include "Math/Quat.h"

#if UE_DEBUG_RECORDING_ENABLED
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "VisualLogger/VisualLoggerCustomVersion.h"
#if UE_DEBUG_RECORDING_USING_VLOG
#include "Misc/DateTime.h"
#endif // UE_DEBUG_RECORDING_USING_VLOG
#endif // UE_DEBUG_RECORDING_ENABLED

#if UE_DEBUG_VISUALIZER_TOOL_ENABLED || UE_DEBUG_RECORDING_USING_VLOG
#define DEPRECATED_VISUAL_LOGGER_MAGIC_NUMBER 0xFAFAAFAF
#define VISUAL_LOGGER_MAGIC_NUMBER_OLD_CUSTOM_VERSION 0xAFAFFAFA
#define VISUAL_LOGGER_MAGIC_NUMBER_CUSTOM_VERSION_CONTAINER 0xBFBFBBFB
#define VISUAL_LOGGER_MAGIC_NUMBER_LATEST VISUAL_LOGGER_MAGIC_NUMBER_CUSTOM_VERSION_CONTAINER
#endif // UE_DEBUG_VISUALIZER_TOOL_ENABLED || UE_DEBUG_RECORDING_USING_VLOG

namespace UE::VisualLogger
{
	const FName NAME_UnnamedCategory = "UnnamedCategory";
}

//----------------------------------------------------------------------//
// FVisualLogShapeElement
//----------------------------------------------------------------------//
FVisualLogShapeElement::FVisualLogShapeElement(const EVisualLoggerShapeElement InType)
	: Type(InType)
{
}

//----------------------------------------------------------------------//
// FVisualLogStatusCategory
//----------------------------------------------------------------------//
bool FVisualLogStatusCategory::GetDesc(int32 Index, FString& Key, FString& Value) const
{
	if (Data.IsValidIndex(Index))
	{
		int32 SplitIdx = INDEX_NONE;
		if (Data[Index].FindChar(TEXT('|'), SplitIdx))
		{
			Key = Data[Index].Left(SplitIdx);
			Value = Data[Index].Mid(SplitIdx + 1);
			return true;
		}
	}

	return false;
}

//----------------------------------------------------------------------//
// FVisualLogEntry
//----------------------------------------------------------------------//
void FVisualLogEntry::InitializeEntry(const double InTimeStamp)
{
	Reset();
	TimeStamp = InTimeStamp;
	WorldTimeStamp = InTimeStamp;
	bIsInitialized = true;

	// Pre-reserve a small amount of capacity to avoid the first 1->4->8 realloc grow steps for the most-used arrays.
	// Each FVisualLogShapeElement is ~120 bytes; this trades ~1KB of working memory per active entry for fewer reallocs.
	ElementsToDraw.Reserve(8);
	LogLines.Reserve(4);
}

void FVisualLogEntry::Reset()
{
	// Entry can be reused so restore flags computed at creation
	const bool bPrevPassedClassAllowList = bPassedClassAllowList;
	const bool bPrevPassedObjectAllowList = bPassedObjectAllowList;
	const bool bPrevIsAllowedToLog = bIsAllowedToLog;

	new (this)FVisualLogEntry();

	bPassedClassAllowList = bPrevPassedClassAllowList;
	bPassedObjectAllowList = bPrevPassedObjectAllowList;
	bIsAllowedToLog = bPrevIsAllowedToLog;
}

void FVisualLogEntry::SetPassedObjectAllowList(const bool bPassed)
{
	bPassedObjectAllowList = bPassed;
	UpdateAllowedToLog();
}

void FVisualLogEntry::UpdateAllowedToLog()
{
	bIsAllowedToLog = bPassedClassAllowList || bPassedObjectAllowList;
}

int32 FVisualLogEntry::AddEvent(const FVisualLogEventBase& Event)
{
	return Events.Add(Event);
}

template<typename T>
FORCEINLINE void AppendMoveArray(TArray<T>& DestArray, TArray<T>& SourceArray)
{
	if (DestArray.IsEmpty())
	{
		// Safe to do a swap
		DestArray = MoveTemp(SourceArray);
	}
	else
	{
		// We have to copy memory from the source to the end of the dest
		DestArray.Append(MoveTemp(SourceArray));
	}
}

void FVisualLogEntry::MoveTo(FVisualLogEntry& Other)
{
	ensureMsgf(bIsInitialized && Other.bIsInitialized, TEXT("Both entries need to be initialized to move to the other"));
	ensureMsgf(TimeStamp == Other.TimeStamp, TEXT("Can only move similar entries"));
	ensureMsgf(bPassedClassAllowList == Other.bPassedClassAllowList, TEXT("Can only move similar entries"));
	ensureMsgf(bPassedObjectAllowList == Other.bPassedObjectAllowList, TEXT("Can only move similar entries"));
	ensureMsgf(bIsAllowedToLog == Other.bIsAllowedToLog, TEXT("Can only move similar entries"));

	AppendMoveArray(Other.Events, Events);
	AppendMoveArray(Other.LogLines, LogLines);
	AppendMoveArray(Other.Status, Status);
	AppendMoveArray(Other.ElementsToDraw, ElementsToDraw);
	AppendMoveArray(Other.HistogramSamples, HistogramSamples);
	AppendMoveArray(Other.DataBlocks, DataBlocks);
	Reset();
}

void FVisualLogEntry::AddText(const FString& TextLine, const FName& CategoryName, ELogVerbosity::Type Verbosity)
{
	LogLines.Add(FVisualLogLine(CategoryName, Verbosity, TextLine));
}

void FVisualLogEntry::AddElement(const FVisualLogShapeElement& Element)
{
	ElementsToDraw.Add(Element);
}

void FVisualLogEntry::AddPath(const TArray<FVector>&Points, const FName & CategoryName, ELogVerbosity::Type Verbosity, const FColor & Color, const FString & Description, uint16 Thickness)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(Description, Color, Thickness, CategoryName);
	Element.Points = Points;
	Element.Type = EVisualLoggerShapeElement::Path;
	Element.Verbosity = Verbosity;
}

void FVisualLogEntry::AddLocation(const FVector& Point, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description, uint16 Thickness)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(Description, Color, Thickness, CategoryName);
	Element.Points.Add(Point);
	Element.Type = EVisualLoggerShapeElement::SinglePoint;
	Element.Verbosity = Verbosity;
}

void FVisualLogEntry::AddSphere(const FVector& Center, float Radius, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description, bool bInUseWires)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(Description, Color, Radius, CategoryName);
	Element.Points.Add(Center);
	Element.Type = bInUseWires ? EVisualLoggerShapeElement::WireSphere : EVisualLoggerShapeElement::Sphere;
	Element.Verbosity = Verbosity;
}

void FVisualLogEntry::AddSegment(const FVector& Start, const FVector& End, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description, uint16 Thickness)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(Description, Color, Thickness, CategoryName);
	Element.Points.Reserve(2);
	Element.Points.Add(Start);
	Element.Points.Add(End);
	Element.Type = EVisualLoggerShapeElement::Segment;
	Element.Verbosity = Verbosity;
}

void FVisualLogEntry::AddArrow(const FVector& Start, const FVector& End, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description, const uint16 Mag)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(EVisualLoggerShapeElement::Arrow);
	Element.Category = CategoryName;
	Element.SetColor(Color);
	Element.Description = Description;
	Element.Points.Reserve(2);
	Element.Points.Add(Start);
	Element.Points.Add(End);
	Element.Verbosity = Verbosity;
	Element.Mag = Mag;
}

void FVisualLogEntry::AddCircle(const FVector& Center, const FVector& UpAxis, const float Radius, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description, const uint16 Thickness, bool bInUseWires)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(EVisualLoggerShapeElement::Circle);
	Element.Category = CategoryName;
	Element.SetColor(Color);
	Element.Thickness = Thickness;
	Element.Description = Description;
	Element.Points.Reserve(3);
	Element.Points.Add(Center);
	Element.Points.Add(UpAxis);
	Element.Points.Add(FVector(Radius, 0., 0.));
	Element.Type = bInUseWires ? EVisualLoggerShapeElement::WireCircle : EVisualLoggerShapeElement::Circle;
	Element.Verbosity = Verbosity;
}

void FVisualLogEntry::AddBox(const FBox& Box, const FMatrix& Matrix, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description, uint16 Thickness, bool bInUseWires)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(Description, Color, Thickness, CategoryName);
	Element.Points.Reserve(2);
	Element.Points.Add(Box.Min);
	Element.Points.Add(Box.Max);
	Element.Type = bInUseWires ? EVisualLoggerShapeElement::WireBox : EVisualLoggerShapeElement::Box;
	Element.Verbosity = Verbosity;
	Element.TransformationMatrix = Matrix;
}

void FVisualLogEntry::AddBoxes(const TArray<FBox>& Boxes, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(EVisualLoggerShapeElement::Box);
	Element.Category = CategoryName;
	Element.Verbosity = Verbosity;
	Element.Points.Reserve(2 * Boxes.Num());
	for (const FBox& Box : Boxes)
	{
		Element.Points.Add(Box.Min);
		Element.Points.Add(Box.Max);
	}
}

void FVisualLogEntry::AddCone(const FVector& Origin, const FVector& Direction, float Length, float AngleWidth, float AngleHeight, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description, uint16 Thickness, bool bInUseWires)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(Description, Color, Thickness, CategoryName);
	Element.Points.Reserve(3);
	Element.Points.Add(Origin);
	Element.Points.Add(Direction);
	Element.Points.Add(FVector(Length, AngleWidth, AngleHeight));
	Element.Type = bInUseWires ? EVisualLoggerShapeElement::WireCone : EVisualLoggerShapeElement::Cone;
	Element.Verbosity = Verbosity;
}

void FVisualLogEntry::AddCylinder(const FVector& Start, const FVector& End, float Radius, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description, uint16 Thickness, bool bInUseWires)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(Description, Color, Thickness, CategoryName);
	Element.Points.Reserve(3);
	Element.Points.Add(Start);
	Element.Points.Add(End);
	Element.Points.Add(FVector(Radius, Thickness, 0));
	Element.Type = bInUseWires ? EVisualLoggerShapeElement::WireCylinder : EVisualLoggerShapeElement::Cylinder;
	Element.Verbosity = Verbosity;
}

void FVisualLogEntry::AddCapsule(const FVector& Base, float HalfHeight, float Radius, const FQuat & Rotation, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description, bool bInUseWires)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(Description, Color, 0, CategoryName);
	Element.Points.Reserve(3);
	Element.Points.Add(Base);
	Element.Points.Add(FVector(HalfHeight, Radius, Rotation.X));
	Element.Points.Add(FVector(Rotation.Y, Rotation.Z, Rotation.W));
	Element.Type = bInUseWires ? EVisualLoggerShapeElement::WireCapsule : EVisualLoggerShapeElement::Capsule;
	Element.Verbosity = Verbosity;
}

void FVisualLogEntry::AddPulledConvex(const TArray<FVector>& ConvexPoints, FVector::FReal MinZ, FVector::FReal MaxZ, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(Description, Color, 0, CategoryName);
	Element.Points.Reserve(1 + ConvexPoints.Num());
	Element.Points.Add(FVector(MinZ, MaxZ, 0.));
	Element.Points.Append(ConvexPoints);
	Element.Type = EVisualLoggerShapeElement::NavAreaMesh;
	Element.Verbosity = Verbosity;
}

void FVisualLogEntry::AddMesh(const TArray<FVector>& Vertices, const TArray<int32>& Indices, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(Description, Color, 0, CategoryName);
	const uint32 FacesNum = Indices.Num() / 3;
	Element.Points.Reserve(1 + Vertices.Num() + FacesNum);
	Element.Points.Add(FVector(Vertices.Num(), FacesNum, 0)); //add header data
	Element.Points.Append(Vertices);
	for (int32 i = 0; i < Indices.Num(); i += 3)
	{
		Element.Points.Add(FVector(Indices[i + 0], Indices[i + 1], Indices[i + 2]));
	}

	Element.Type = EVisualLoggerShapeElement::Mesh;
	Element.Verbosity = Verbosity;
}

void FVisualLogEntry::AddConvexElement(const TArray<FVector>& Points, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(Description, Color, 0, CategoryName);
	Element.Points = Points;
	Element.Verbosity = Verbosity;
	Element.Type = EVisualLoggerShapeElement::Polygon;
}

void FVisualLogEntry::AddHistogramData(const FVector2D& DataSample, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FName& GraphName, const FName& DataName)
{
	FVisualLogHistogramSample& Sample = HistogramSamples.Emplace_GetRef();
	Sample.Category = CategoryName;
	Sample.GraphName = GraphName;
	Sample.DataName = DataName;
	Sample.SampleValue = DataSample;
	Sample.Verbosity = Verbosity;
}

void FVisualLogEntry::AddCoordinateSystem(const FVector& AxisLoc, const FRotator& AxisRot, const float Scale, const FName& CategoryName, ELogVerbosity::Type Verbosity, const FColor& Color, const FString& Description, uint16 Thickness)
{
	FVisualLogShapeElement& Element = ElementsToDraw.Emplace_GetRef(Description, Color, Thickness, CategoryName);
	Element.Type = EVisualLoggerShapeElement::CoordinateSystem;
	Element.Verbosity = Verbosity;
	Element.Points.Reserve(3);
	Element.Points.Add(AxisLoc);
	Element.Points.Add(AxisRot.Vector());
	Element.Points.Add(FVector(Scale, 0., 0.));
}

FVisualLogDataBlock& FVisualLogEntry::AddDataBlock(const FString& TagName, const TArray<uint8>& BlobDataArray, const FName& CategoryName, ELogVerbosity::Type Verbosity)
{
	FVisualLogDataBlock& DataBlock = DataBlocks.Emplace_GetRef();
	DataBlock.Category = CategoryName;
	DataBlock.TagName = *TagName;
	DataBlock.Data = BlobDataArray;
	DataBlock.Verbosity = Verbosity;
	return DataBlock;
}

#if UE_DEBUG_RECORDING_ENABLED
FArchive& operator<<(FArchive& Ar, FVisualLogDataBlock& Data)
{
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!
	// Make sure to add proper versioning for any modifications
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!

	FVisualLoggerHelpers::Serialize(Ar, Data.TagName);
	FVisualLoggerHelpers::Serialize(Ar, Data.Category);
	Ar << Data.Verbosity;
	Ar << Data.Data;
	Ar << Data.UniqueId;

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FVisualLogHistogramSample& Sample)
{
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!
	// Make sure to add proper versioning for any modifications
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!

	FVisualLoggerHelpers::Serialize(Ar, Sample.Category);
	FVisualLoggerHelpers::Serialize(Ar, Sample.GraphName);
	FVisualLoggerHelpers::Serialize(Ar, Sample.DataName);
	Ar << Sample.Verbosity;

	if (Ar.CustomVer(EVisualLoggerVersion::GUID) >= EVisualLoggerVersion::LargeWorldCoordinatesAndLocationValidityFlag)
	{
		Ar << Sample.SampleValue;
	}
	else
	{
		FVector2f SampleValueFlt;
		Ar << SampleValueFlt;
		Sample.SampleValue = FVector2D(SampleValueFlt);
	}

	Ar << Sample.UniqueId;

	return Ar;
}

FArchive& operator<<(FArchive& Ar, EVisualLoggerShapeElement& Shape)
{
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!
	// Make sure to add proper versioning for any modifications
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!

	uint8 ShapeAsInt = (uint8)Shape;
	Ar << ShapeAsInt;

	if (Ar.IsLoading())
	{
		Shape = (EVisualLoggerShapeElement)ShapeAsInt;
	}

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FVisualLogShapeElement& Element)
{
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!
	// Make sure to add proper versioning for any modifications
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!

	FVisualLoggerHelpers::Serialize(Ar, Element.Category);
	Ar << Element.Description;
	Ar << Element.Verbosity;
	const int32 VLogsVer = Ar.CustomVer(EVisualLoggerVersion::GUID);

	const bool bUseLargeWorldCoordinates = (VLogsVer >= EVisualLoggerVersion::LargeWorldCoordinatesAndLocationValidityFlag);
	
	if (VLogsVer >= EVisualLoggerVersion::TransformationForShapes)
	{
		if (bUseLargeWorldCoordinates)
		{
			Ar << Element.TransformationMatrix;
		}
		else
		{
			FMatrix44f TransformationMatrixFlt;
        	Ar << TransformationMatrixFlt;
        	Element.TransformationMatrix = FMatrix(TransformationMatrixFlt);
		}
	}

	if (bUseLargeWorldCoordinates)
	{
		Ar << Element.Points;
	}
	else
	{
		TArray<FVector3f> FltPoints;
		Ar << FltPoints;
		Element.Points.Reserve(FltPoints.Num());
		for (FVector3f Point : FltPoints)
		{
			Element.Points.Emplace(Point);
		}
	}

	Ar << Element.UniqueId;
	Ar << Element.Type;

	if (VLogsVer >= EVisualLoggerVersion::FullColor)
	{
		Ar << Element.Color;
	}
	else
	{
		// Legacy format packed RGBA into 2 bits per channel. Decode with the
		// historical bit layout so existing recordings keep their (quantized)
		// colors when replayed.
		uint8 PackedColor = 0;
		Ar << PackedColor;
		FColor Decoded(((PackedColor & 0xc0) << 24) | ((PackedColor & 0x30) << 18) | ((PackedColor & 0x0c) << 12) | ((PackedColor & 0x03) << 6));
		Decoded.A = (Decoded.A * 255) / 192;
		Element.Color = Decoded;
	}

	Ar << Element.Thickness;

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FVisualLogEvent& Event)
{
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!
	// Make sure to add proper versioning for any modifications
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!

	Ar << Event.Name;
	Ar << Event.UserFriendlyDesc;
	Ar << Event.Verbosity;

	int32 NumberOfTags = Event.EventTags.Num();
	Ar << NumberOfTags;
	if (Ar.IsLoading())
	{
		for (int32 Index = 0; Index < NumberOfTags; ++Index)
		{
			FName Key = NAME_None;
			int32 Value = 0;
			FVisualLoggerHelpers::Serialize(Ar, Key);
			Ar << Value;
			Event.EventTags.Add(Key, Value);
		}
	}
	else
	{
		for (auto& CurrentTag : Event.EventTags)
		{
			FVisualLoggerHelpers::Serialize(Ar, CurrentTag.Key);
			Ar << CurrentTag.Value;
		}
	}

	Ar << Event.Counter;
	Ar << Event.UserData;
	FVisualLoggerHelpers::Serialize(Ar, Event.TagName);

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FVisualLogLine& LogLine)
{
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!
	// Make sure to add proper versioning for any modifications
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!

	const int32 VLogsStreamObjectVer = Ar.CustomVer(FUE5MainStreamObjectVersion::GUID);

	FVisualLoggerHelpers::Serialize(Ar, LogLine.Category);
	FVisualLoggerHelpers::Serialize(Ar, LogLine.TagName);
	Ar << LogLine.Verbosity;
	Ar << LogLine.UniqueId;
	Ar << LogLine.UserData;

	if (VLogsStreamObjectVer > FUE5MainStreamObjectVersion::VisualLoggerAddedSeparateWorldTime)
	{
		Ar << LogLine.Color;
		Ar << LogLine.bMonospace;
	}

	Ar << LogLine.Line;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FVisualLogStatusCategory& Status)
{
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!
	// Make sure to add proper versioning for any modifications
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!

	Ar << Status.Category;
	Ar << Status.Data;

	const int32 VLogsVer = Ar.CustomVer(EVisualLoggerVersion::GUID);
	if (VLogsVer >= EVisualLoggerVersion::StatusCategoryWithChildren)
	{
		int32 NumChildren = Status.Children.Num();
		Ar << NumChildren;
		if (Ar.IsLoading())
		{
			for (int32 Index = 0; Index < NumChildren; ++Index)
			{
				FVisualLogStatusCategory CurrentChild;
				Ar << CurrentChild;
				Status.Children.Add(CurrentChild);
			}
		}
		else
		{
			for (auto& CurrentChild : Status.Children)
			{
				Ar << CurrentChild;
			}
		}
	}
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FVisualLogEntry& LogEntry)
{
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!
	// Make sure to add proper versioning for any modifications
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!

	const int32 VLogsOldVer = Ar.CustomVer(EVisualLoggerVersion::GUID);
	const int32 VLogsStreamObjectVer = Ar.CustomVer(FUE5MainStreamObjectVersion::GUID);

	if (VLogsStreamObjectVer >= FUE5MainStreamObjectVersion::VisualLoggerTimeStampAsDouble)
	{
		Ar << LogEntry.TimeStamp;
	}
	else
	{
		float TimeStampFlt = static_cast<float>(LogEntry.TimeStamp);
		Ar << TimeStampFlt;
		LogEntry.TimeStamp = TimeStampFlt;
	}

	if (VLogsStreamObjectVer < FUE5MainStreamObjectVersion::VisualLoggerAddedSeparateWorldTime)
	{
		LogEntry.WorldTimeStamp = LogEntry.TimeStamp;
	}
	else
	{
		Ar << LogEntry.WorldTimeStamp;
	}

	if (VLogsOldVer >= EVisualLoggerVersion::LargeWorldCoordinatesAndLocationValidityFlag)
	{
		Ar << LogEntry.Location;

		uint8 bTempIsLocationValid = (LogEntry.bIsLocationValid != 0);
		Ar.SerializeBits(&bTempIsLocationValid, 1);
		LogEntry.bIsLocationValid = bTempIsLocationValid != 0;
	}
	else
	{
		FVector3f LocationFlt(LogEntry.Location);
		Ar << LocationFlt;
		LogEntry.Location = FVector(LocationFlt);
	}

	Ar << LogEntry.LogLines;
	Ar << LogEntry.Status;
	Ar << LogEntry.Events;
	Ar << LogEntry.ElementsToDraw;
	Ar << LogEntry.DataBlocks;
	
	if (VLogsOldVer > EVisualLoggerVersion::Initial)
	{
		Ar << LogEntry.HistogramSamples;
	}

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FVisualLogDevice::FVisualLogEntryItem& FrameCacheItem)
{
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!
	// Make sure to add proper versioning for any modifications
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!

	const int32 VLogsVer = Ar.CustomVer(EVisualLoggerVersion::GUID);
	const int32 FortniteMainLogsVer = Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID);

	FVisualLoggerHelpers::Serialize(Ar, FrameCacheItem.OwnerName);
	if (FortniteMainLogsVer >= FFortniteMainBranchObjectVersion::VisualLoggerSupportDisplayName)
	{
		FVisualLoggerHelpers::Serialize(Ar, FrameCacheItem.OwnerDisplayName);
	}
	else if(Ar.IsLoading())
	{
		// Fallback to owner name for serialized data where there was no owner display name : 
		FrameCacheItem.OwnerDisplayName = FrameCacheItem.OwnerName;
	}

	if (VLogsVer >= EVisualLoggerVersion::AddedOwnerClassName)
	{
		FVisualLoggerHelpers::Serialize(Ar, FrameCacheItem.OwnerClassName);
	}

	Ar << FrameCacheItem.Entry;

	return Ar;
}

FArchive& FVisualLoggerHelpers::Serialize(FArchive& Ar, FName& Name)
{
	// Serialize the FName as a string
	if (Ar.IsLoading())
	{
		FString StringName;
		Ar << StringName;
		Name = FName(*StringName);
	}
	else
	{
		FString StringName = Name.ToString();
		Ar << StringName;
	}
	return Ar;
}

#if UE_DEBUG_RECORDING_USING_VLOG
FString FVisualLoggerHelpers::GenerateTemporaryFilename(const FString& FileExt)
{
	return FString::Printf(TEXT("VTEMP_%s.%s"), *FDateTime::Now().ToString(), *FileExt);
}

FString FVisualLoggerHelpers::GenerateFilename(const FString& TempFileName, const FString& Prefix, double StartRecordingTime, double EndTimeStamp)
{
	const FString FullFilename = FString::Printf(TEXT("%s_%s"), *Prefix, *TempFileName);
	const FString TimeFrameString = FString::Printf(TEXT("%" INT64_FMT "-%" INT64_FMT "_"), FMath::TruncToInt(StartRecordingTime), FMath::TruncToInt(EndTimeStamp));
	return FullFilename.Replace(TEXT("VTEMP_"), *TimeFrameString, ESearchCase::CaseSensitive);
}
#endif //UE_DEBUG_RECORDING_USING_VLOG

#endif // UE_DEBUG_RECORDING_ENABLED

#if UE_DEBUG_VISUALIZER_TOOL_ENABLED || UE_DEBUG_RECORDING_USING_VLOG
FArchive& FVisualLoggerHelpers::Serialize(FArchive& Ar, TArray<FVisualLogDevice::FVisualLogEntryItem>& RecordedLogs)
{
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!
	// Be aware that this serialization is not managing custom versions like packages
	// so we need to handle newly added custom versions below (i.e., SetCustomVersion)
	//!!!!!!!!!!!!!!!! Warning !!!!!!!!!!!!!!!

	Ar.UsingCustomVersion(EVisualLoggerVersion::GUID);
	Ar.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);

	if (Ar.IsLoading())
	{
		TArray<FVisualLogDevice::FVisualLogEntryItem> CurrentFrame;
		while (Ar.AtEnd() == false)
		{
			int32 FrameTag = VISUAL_LOGGER_MAGIC_NUMBER_LATEST;
			Ar << FrameTag;
			if (FrameTag != DEPRECATED_VISUAL_LOGGER_MAGIC_NUMBER && FrameTag != VISUAL_LOGGER_MAGIC_NUMBER_OLD_CUSTOM_VERSION && FrameTag != VISUAL_LOGGER_MAGIC_NUMBER_CUSTOM_VERSION_CONTAINER)
			{
				break;
			}

			if (FrameTag == VISUAL_LOGGER_MAGIC_NUMBER_CUSTOM_VERSION_CONTAINER)
			{
				FCustomVersionContainer CustomVersions;
				CustomVersions.Serialize(Ar);
				Ar.SetCustomVersions(CustomVersions);
			}
			else
			{
				// We need to add the newly introduced custom versions when loading older archives
				Ar.SetCustomVersion(FUE5MainStreamObjectVersion::GUID, FUE5MainStreamObjectVersion::BeforeCustomVersionWasAdded, TEXT("VisualLogger"));
				Ar.SetCustomVersion(FFortniteMainBranchObjectVersion::GUID, FFortniteMainBranchObjectVersion::BeforeCustomVersionWasAdded, TEXT("VisualLogger"));

				if (FrameTag == VISUAL_LOGGER_MAGIC_NUMBER_OLD_CUSTOM_VERSION)
				{
					int32 ArchiveOldVer = -1;
					Ar << ArchiveOldVer;
					check(ArchiveOldVer >= 0);

					Ar.SetCustomVersion(EVisualLoggerVersion::GUID, ArchiveOldVer, TEXT("VisualLogger"));
				}
				else // DEPRECATED_VISUAL_LOGGER_MAGIC_NUMBER
				{
					Ar.SetCustomVersion(EVisualLoggerVersion::GUID, EVisualLoggerVersion::Initial, TEXT("VisualLogger"));
				}
			}

			Ar << CurrentFrame;
			RecordedLogs.Append(CurrentFrame);
			CurrentFrame.Reset();
		}
	}
	else
	{
		int32 FrameTag = VISUAL_LOGGER_MAGIC_NUMBER_LATEST;
		Ar << FrameTag;

		FCustomVersionContainer CustomVersions = Ar.GetCustomVersions();
		CustomVersions.Serialize(Ar);

		Ar << RecordedLogs;
	}

	return Ar;
}
#endif // UE_DEBUG_VISUALIZER_TOOL_ENABLED || UE_DEBUG_RECORDING_USING_VLOG

#if UE_DEBUG_VISUALIZER_TOOL_ENABLED
void FVisualLoggerHelpers::GetCategories(const FVisualLogEntry& EntryItem, TArray<FVisualLoggerCategoryVerbosityPair>& OutCategories)
{
	for (const auto& Element : EntryItem.Events)
	{
		OutCategories.AddUnique(FVisualLoggerCategoryVerbosityPair(*Element.Name, Element.Verbosity));
	}

	for (const auto& Element : EntryItem.LogLines)
	{
		OutCategories.AddUnique(FVisualLoggerCategoryVerbosityPair(Element.Category, Element.Verbosity));
	}

	for (const auto& Element : EntryItem.ElementsToDraw)
	{
		OutCategories.AddUnique(FVisualLoggerCategoryVerbosityPair(Element.Category, Element.Verbosity));
	}

	for (const auto& Element : EntryItem.HistogramSamples)
	{
		OutCategories.AddUnique(FVisualLoggerCategoryVerbosityPair(Element.Category, Element.Verbosity));
	}

	for (const auto& Element : EntryItem.DataBlocks)
	{
		OutCategories.AddUnique(FVisualLoggerCategoryVerbosityPair(Element.Category, Element.Verbosity));
	}
}

void FVisualLoggerHelpers::GetHistogramCategories(const FVisualLogEntry& EntryItem, TMap<FString, TArray<FString> >& OutCategories)
{
	for (const auto& CurrentSample : EntryItem.HistogramSamples)
	{
		auto& DataNames = OutCategories.FindOrAdd(CurrentSample.GraphName.ToString());
		if (DataNames.Find(CurrentSample.DataName.ToString()) == INDEX_NONE)
		{
			DataNames.AddUnique(CurrentSample.DataName.ToString());
		}
	}
}
#endif // UE_DEBUG_VISUALIZER_TOOL_ENABLED

#endif // UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_VISUALIZER_TOOL_ENABLED
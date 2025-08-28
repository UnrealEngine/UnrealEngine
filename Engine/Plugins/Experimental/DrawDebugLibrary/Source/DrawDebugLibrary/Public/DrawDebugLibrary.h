// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"
#include "EngineDefines.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "DrawDebugLibrary.generated.h"

#define UE_API DRAWDEBUGLIBRARY_API

class FPrimitiveDrawInterface;
struct FReferenceSkeleton;
struct FTransformTrajectory;
struct FAnimInstanceProxy;

class FDrawDebugLibraryModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

/** Blueprint accessible version of log verbosity for the Visual Logger Drawer */
UENUM(BlueprintType)
enum class EDrawDebugLogVerbosity : uint8
{
	/** Always prints a fatal error to console (and log file) and crashes (even if logging is disabled) */
	Fatal,

	/**
	 * Prints an error to console (and log file).
	 * Commandlets and the editor collect and report errors. Error messages result in commandlet failure.
	 */
	Error,

	/**
	 * Prints a warning to console (and log file).
	 * Commandlets and the editor collect and report warnings. Warnings can be treated as an error.
	 */
	Warning,

	/** Prints a message to console (and log file) */
	Display,

	/** Prints a message to a log file (does not print to console) */
	Log,

	/**
	 * Prints a verbose message to a log file (if Verbose logging is enabled for the given category,
	 * usually used for detailed logging)
	 */
	Verbose,

	/**
	 * Prints a verbose message to a log file (if VeryVerbose logging is enabled,
	 * usually used for detailed logging that would otherwise spam output)
	 */
	VeryVerbose,
};

/**
 * A simple Blueprint wrapper around different objects that are capable of debug drawing. This allows us to use the same blueprint interface and
 * functions for debug drawing if we are drawing using a UWorld object or a FPrimitiveDrawInterface object (for example). Since this contains raw 
 * pointers it should not be stored anywhere as these could become stale. It should always be treated as a temporary object.
 */
USTRUCT(BlueprintType)
struct FDebugDrawer
{
	GENERATED_BODY()

public:

	/** Primitive Draw Interface - used for drawing in editor viewports. */
	FPrimitiveDrawInterface* PDI = nullptr;

	/** World object - used for normal debug drawing. */
	UWorld* World = nullptr;

	/** Anim Instance Proxy Object - used for debug drawing in an AnimNode. */
	FAnimInstanceProxy* AnimInstanceProxy = nullptr;

	/** Visual Logger Object - used for writing to the visual logger. */
	UObject* VisualLoggerObject = nullptr;

	/** Visual Logger Category. */
	FName VisualLoggerCategory = NAME_None;

	/** Visual Logger Verbosity. */
	ELogVerbosity::Type VisualLoggerVerbosity = ELogVerbosity::Display;
};

/**
 * A blueprint library of additional debug draw functions that unifies drawing between the PDI and World Debug Drawing functions.
 *
 * The built-in world debug draw functions are only accessible via blueprints for actor types or other classes which have an implicit World associated
 * with them. Here we provide blueprint-accessible debug draw functions that are accessible from anywhere (as long as you have either a world or
 * PDI variable accessibly) and we also provide functions for debug drawing a number of additional types of things.
 */
UCLASS(BlueprintType)
class UDrawDebugLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public: // Drawers

	/** Make a null debug drawer which ignores draw commands */
	UFUNCTION(BlueprintPure, Category = "Draw Debug Library")
	static UE_API FDebugDrawer MakeNullDebugDrawer();

	/** Make a debug debugger from the current "Self" object */
	UFUNCTION(BlueprintPure, Category = "Draw Debug Library", meta = (DevelopmentOnly, DefaultToSelf = "Object", HidePin = "Object"))
	static UE_API FDebugDrawer MakeDebugDrawer(UObject* Object);

	/** Make a debug drawer for a UObject */
	UFUNCTION(BlueprintPure, Category = "Draw Debug Library", meta = (DevelopmentOnly))
	static UE_API FDebugDrawer MakeObjectDebugDrawer(UObject* Object);

	/** Make a debug drawer for a UWorld */
	static UE_API FDebugDrawer MakeWorldDebugDrawer(UWorld* World);

	/** Make a debug drawer for an AnimInstanceProxy */
	static UE_API FDebugDrawer MakeAnimInstanceProxyDebugDrawer(FAnimInstanceProxy* AnimInstanceProxy);

	/** Make a debug drawer for a FPrimitiveDrawInterface */
	static UE_API FDebugDrawer MakePDIDebugDrawer(FPrimitiveDrawInterface* PrimitiveDrawInterface);

	/** Make a debug drawer for the Visual Logger from the current "Self" object */
	UFUNCTION(BlueprintPure, Category = "Draw Debug Library", meta = (DevelopmentOnly, DefaultToSelf = "Object", HidePin = "Object"))
	static UE_API FDebugDrawer MakeVisualLoggerDebugDrawer(UObject* Object, const FName Category = TEXT("LogDrawDebugLibrary"), const EDrawDebugLogVerbosity Verbosity = EDrawDebugLogVerbosity::Display, const bool bDrawToScene = true);

	/** Make a debug drawer for the Visual Logger */
	UFUNCTION(BlueprintPure, Category = "Draw Debug Library", meta = (DevelopmentOnly))
	static UE_API FDebugDrawer MakeVisualLoggerDebugDrawerFromObject(UObject* Object, const FName Category = TEXT("LogDrawDebugLibrary"), const EDrawDebugLogVerbosity Verbosity = EDrawDebugLogVerbosity::Display, const bool bDrawToScene = true);
	static UE_API FDebugDrawer MakeVisualLoggerDebugDrawerFromObjectWithCategory(UObject* Object, const FLogCategoryBase& Category, const ELogVerbosity::Type Verbosity = ELogVerbosity::Display, const bool bDrawToScene = true);

	/** Make a debug drawer by merging multiple other debug drawers of different types */
	UFUNCTION(BlueprintPure, Category = "Draw Debug Library", meta = (DevelopmentOnly))
	static UE_API FDebugDrawer MakeMergedDebugDrawer(const TArray<FDebugDrawer>& DebugDrawers);
	static UE_API FDebugDrawer MakeMergedDebugDrawerArrayView(const TArrayView<const FDebugDrawer> DebugDrawers);

public: // Visual Debugger Logging

	/** Log a string to the visual logger. Only does anything with a VisualLoggerDebugDrawer. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "String"))
	static UE_API void LogVisualLoggerString(const FDebugDrawer& Drawer, const FString& String, const FLinearColor Color = FLinearColor::Red);
	static UE_API void LogVisualLoggerStringView(const FDebugDrawer& Drawer, const FStringView String, const FLinearColor Color = FLinearColor::Red);

	/** Log some text to the visual logger. Only does anything with a VisualLoggerDebugDrawer. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Text"))
	static UE_API void LogVisualLoggerText(const FDebugDrawer& Drawer, const FText& Text, const FLinearColor Color = FLinearColor::Red);

public: // Convenience functions

	/** Convenience function for making an array of linearly spaced float values */
	UFUNCTION(BlueprintPure = true, Category = "Draw Debug Library")
	static UE_API void MakeLinearlySpacedFloatArray(TArray<float>& OutValues, const float Start = 0.0f, const float Stop = 1.0f, const int32 Num = 10);

	/** Convenience function that adds a float to the end of an array, popping values from the front once the max is reached */
	UFUNCTION(BlueprintPure = false, Category = "Draw Debug Library")
	static UE_API void AddToFloatHistoryArray(UPARAM(ref) TArray<float>& InOutValues, const float NewValue = 0.0f, const int32 MaxHistoryNum = 60);

	/** Convenience function that adds a vector to the end of an array, popping values from the front once the max is reached */
	UFUNCTION(BlueprintPure = false, Category = "Draw Debug Library")
	static UE_API void AddToVectorHistoryArray(UPARAM(ref) TArray<FVector>& InOutValues, const FVector NewValue = FVector::ZeroVector, const int32 MaxHistoryNum = 60);

public: // Point & Line

	/** Debug Draw a point */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location"))
	static UE_API void DrawDebugPoint(const FDebugDrawer& Drawer, const FVector& Location, const FLinearColor Color = FLinearColor::Red, const float Size = 0.0f, const bool bDepthTest = true);

	/** Debug Draw points. These should be preferred over DrawDebugPoint where possible as it will batch drawing when required such as when using the visual logger. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly))
	static UE_API void DrawDebugPoints(const FDebugDrawer& Drawer, const TArray<FVector>& Locations, const FLinearColor Color = FLinearColor::Red, const float Size = 0.0f, const bool bDepthTest = true);
	static UE_API void DrawDebugPointsArrayView(const FDebugDrawer& Drawer, const TArrayView<const FVector> Locations, const FLinearColor Color = FLinearColor::Red, const float Size = 0.0f, const bool bDepthTest = true);

	/** Debug Draw a line */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "StartLocation, EndLocation"))
	static UE_API void DrawDebugLine(const FDebugDrawer& Drawer, const FVector& StartLocation, const FVector& EndLocation, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw lines. These should be preferred over DrawDebugLine where possible as it will batch drawing when required such as when using the visual logger. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly))
	static UE_API void DrawDebugLines(const FDebugDrawer& Drawer, const TArray<FVector>& StartLocations, const TArray<FVector>& EndLocations, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);
	static UE_API void DrawDebugLinesArrayView(const FDebugDrawer& Drawer, const TArrayView<const FVector> StartLocations, const TArrayView<const FVector> EndLocations, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);
	static UE_API void DrawDebugLinesPairsArrayView(const FDebugDrawer& Drawer, const TArrayView<const TPair<FVector, FVector>> Segments, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);

public: // Basic Shapes

	/** Debug Draw a triangular base pyramid */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugTriangularBasePyramid(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const FLinearColor Color = FLinearColor::Red, const float Length = 20.0f, const float Width = 20.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw a square base pyramid */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugSquareBasePyramid(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const FLinearColor Color = FLinearColor::Red, const float Length = 20.0f, const float Width = 20.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw a cone */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugCone(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const FLinearColor Color = FLinearColor::Red, const float Length = 20.0f, const float Radius = 10.0f, const int32 Segments = 9, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw an arc around the XY axis */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugArc(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const float Angle = 360.0f, const FLinearColor Color = FLinearColor::Red, const float Radius = 10.0f, const float Thickness = 0.0f, const int32 Segments = 17, const bool bDepthTest = true);

	/** Debug Draw an circle around the XY axis */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugCircle(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const FLinearColor Color = FLinearColor::Red, const float Radius = 10.0f, const float Thickness = 0.0f, const int32 Segments = 17, const bool bDepthTest = true);

	/** Debug Draw the outline of a circle (two circles) around the XY axis */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugCircleOutline(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const FLinearColor Color = FLinearColor::Red, const float InnerRadius = 10.0f, const float OuterRadius = 15.0f, const float Thickness = 0.0f, const int32 Segments = 17, const bool bDepthTest = true);

	/** Debug Draw an axis-aligned cross */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugLocator(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const FLinearColor Color = FLinearColor::Red, const float DrawRadius = 10.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw an axis-aligned cross rotated by 45 degrees */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugCrossLocator(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const FLinearColor Color = FLinearColor::Red, const float DrawRadius = 10.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw an oriented box */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugBox(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const FVector HalfExtents = FVector(10.0f, 10.0f, 10.0f), const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw a sphere */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugSphere(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const FLinearColor Color = FLinearColor::Red, const float Radius = 10.0f, const float Thickness = 0.0f, const int32 Segments = 8, const bool bDepthTest = true);

	/** Debug Draw a capsule */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugCapsule(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const FLinearColor Color = FLinearColor::Red, const float Radius = 10.0f, const float HalfLength = 10.0f, const float Thickness = 0.0f, const int32 Segments = 8, const bool bDepthTest = true);

	/** Debug Draw a Frustum */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "FrustumToWorld"))
	static UE_API void DrawDebugFrustum(const FDebugDrawer& Drawer, const FMatrix& FrustumToWorld, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);


public: // Arrows

	/** Debug Draw an arrow */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "StartLocation, EndLocation"))
	static UE_API void DrawDebugArrow(const FDebugDrawer& Drawer, const FVector& StartLocation, const FVector& EndLocation, const FLinearColor Color = FLinearColor::Red, const float ArrowHeadSize = 20.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw an arrow with an orientation */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugOrientedArrow(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const float Length = 100.0f, const FLinearColor Color = FLinearColor::Red, const float ArrowHeadSize = 20.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw an arrow with a four-way head */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "StartLocation, EndLocation"))
	static UE_API void DrawDebugFourWayArrow(const FDebugDrawer& Drawer, const FVector& StartLocation, const FVector& EndLocation, const FLinearColor Color = FLinearColor::Red, const float ArrowHeadSize = 20.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Draws an arrow pointing down at the location surrounded by a circle */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location"))
	static UE_API void DrawDebugGroundTargetArrow(const FDebugDrawer& Drawer, const FVector& Location, const FLinearColor Color = FLinearColor::Red, const float Length = 100.0f, const float ArrowHeadSize = 20.0f, const float Radius = 10.0f, const int32 Segements = 17, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw an arrow with a triangular arrowhead */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "StartLocation, EndLocation"))
	static UE_API void DrawTriangularArrow(const FDebugDrawer& Drawer, const FVector& StartLocation, const FVector& EndLocation, const FLinearColor Color = FLinearColor::Red, const float ArrowHeadSize = 20.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw an arrow with a square arrowhead */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "StartLocation, EndLocation"))
	static UE_API void DrawSquareArrow(const FDebugDrawer& Drawer, const FVector& StartLocation, const FVector& EndLocation, const FLinearColor Color = FLinearColor::Red, const float ArrowHeadSize = 20.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw an arrow with a cone arrowhead */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "StartLocation, EndLocation"))
	static UE_API void DrawConeArrow(const FDebugDrawer& Drawer, const FVector& StartLocation, const FVector& EndLocation, const FLinearColor Color = FLinearColor::Red, const float ArrowHeadSize = 20.0f, const float Thickness = 0.0f, const int32 Segments = 9, const bool bDepthTest = true);

	/** Draws a flat 2d arrow motif */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugFlatArrow(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const FLinearColor Color = FLinearColor::Red, const float Length = 20.0f, const float Width = 10.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

public: // Splines

	/** Debug Draw the start section of a catmull rom spline */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "V0, V1, V2"))
	static UE_API void DrawDebugCatmullRomSplineStart(const FDebugDrawer& Drawer, const FVector& V0, const FVector& V1, const FVector& V2, const bool bMonotonic = false, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const int32 Segments = 15, const bool bDepthTest = true);

	/** Debug Draw the end section of a catmull rom spline */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "V0, V1, V2"))
	static UE_API void DrawDebugCatmullRomSplineEnd(const FDebugDrawer& Drawer, const FVector& V0, const FVector& V1, const FVector& V2, const bool bMonotonic = false, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const int32 Segments = 15, const bool bDepthTest = true);

	/** Debug Draw a full segment of a catmull rom spline */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "V0, V1, V2, V3"))
	static UE_API void DrawDebugCatmullRomSplineSection(const FDebugDrawer& Drawer, const FVector& V0, const FVector& V1, const FVector& V2, const FVector& V3, const bool bMonotonic = false, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const int32 Segments = 15, const bool bDepthTest = true);

	/** Debug Draw a catmull rom spline */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly))
	static UE_API void DrawDebugCatmullRomSpline(const FDebugDrawer& Drawer, const TArray<FVector>& Points, const bool bMonotonic = false, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const int32 Segments = 15, const bool bDepthTest = true);
	static UE_API void DrawDebugCatmullRomSplineArrayView(const FDebugDrawer& Drawer, const TArrayView<const FVector> Points, const bool bMonotonic = false, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const int32 Segments = 15, const bool bDepthTest = true);

public: // Variable Types

	/** Debug Draw an angle */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugAngle(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const float Angle = 0.0f, const float LineLength = 10.0f, const float AngleRadius = 5.0f, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const int32 Segments = 17, const bool bDepthTest = true);

	/** Debug Draw a sphere at the given location */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location"))
	static UE_API void DrawDebugLocation(const FDebugDrawer& Drawer, const FVector& Location, const FLinearColor Color = FLinearColor::Red, const float DrawRadius = 10.0f, const float Thickness = 0.0f, const int32 Segments = 8, const bool bDepthTest = true);

	/** Debug Draw spheres at the given locations */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly))
	static UE_API void DrawDebugLocations(const FDebugDrawer& Drawer, const TArray<FVector>& Locations, const FLinearColor Color = FLinearColor::Red, const float DrawRadius = 10.0f, const float Thickness = 0.0f, const int32 Segments = 8, const bool bDepthTest = true);
	static UE_API void DrawDebugLocationsArrayView(const FDebugDrawer& Drawer, const TArrayView<const FVector> Locations, const FLinearColor Color = FLinearColor::Red, const float DrawRadius = 10.0f, const float Thickness = 0.0f, const int32 Segments = 8, const bool bDepthTest = true);

	/** Draws a rotation */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugRotation(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const float DrawRadius = 10.0f, const float Thickness = 0.0f, const float Opacity = 1.0f, const bool bDepthTest = true);

	/** Draws an array of transforms */
	static UE_API void DrawDebugRotationsQuatArrayView(
		const FDebugDrawer& Drawer,
		const TArrayView<const FVector> Locations,
		const TArrayView<const FQuat4f> Rotations,
		const float DrawRadius = 10.0f,
		const float Thickness = 0.0f,
		const float Opacity = 1.0f,
		const bool bDepthTest = true);

	/** Debug Draw an arrow at the given location facing in the given direction */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Direction"))
	static UE_API void DrawDebugDirection(const FDebugDrawer& Drawer, const FVector& Location, const FVector& Direction = FVector::ForwardVector, const FLinearColor Color = FLinearColor::Red, const float DrawArrowLength = 100.0f, const float ArrowHeadScale = 1.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw a line at the given location scaled by the given velocity */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Velocity"))
	static UE_API void DrawDebugVelocity(const FDebugDrawer& Drawer, const FVector& Location, const FVector& Velocity, const FLinearColor Color = FLinearColor::Red, const float DrawVelocityLineScale = 1.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug draw velocities */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly))
	static UE_API void DrawDebugVelocities(const FDebugDrawer& Drawer, const TArray<FVector>& Locations, const TArray<FVector>& Velocities, const FLinearColor Color = FLinearColor::Red, const float DrawVelocityLineScale = 1.0f, const float Thickness = 0.0f, const bool bDepthTest = true);
	static UE_API void DrawDebugVelocitiesArrayView(const FDebugDrawer& Drawer, const TArrayView<const FVector> Locations, const TArrayView<const FVector> Velocities, const FLinearColor Color = FLinearColor::Red, const float DrawVelocityLineScale = 1.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw a set of axes at the given transform */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Transform"))
	static UE_API void DrawDebugTransform(const FDebugDrawer& Drawer, const FTransform& Transform, const float DrawRadius = 10.0f, const float Thickness = 0.0f, const float Opacity = 1.0f, const bool bDepthTest = true);

	/** Draws an array of transforms */
	static UE_API void DrawDebugTransformsArrayView(
		const FDebugDrawer& Drawer,
		const TArrayView<const FVector> Locations,
		const TArrayView<const FQuat4f> Rotations,
		const TArrayView<const FVector3f> Scales,
		const float DrawRadius = 10.0f,
		const float Thickness = 0.0f,
		const float Opacity = 1.0f,
		const bool bDepthTest = true);

	/** Debug draw a phase-representation of an event at a location */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location"))
	static UE_API void DrawDebugEvent(const FDebugDrawer& Drawer, bool bTimeUntilEventKnown, const float TimeUntilEvent, const FVector& Location, const FLinearColor Color = FLinearColor::Red, const float Size = 20.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

public: // Complex Objects

	/** Debug draw a basic chair shape */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugChair(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const float Width = 40.0f, const float SeatHeight = 40.0f, const float BackHeight = 40.0f, const float BackTilt = 10.0f, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug draw a basic door shape */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugDoor(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const float OpenAngle = 0.0f, const float Width = 100.0f, const float Height = 200.0f, const float Inset = 5.0f, const float HandleHeight = 90.0f, const float HandleOffset = 20.0f, const float HandleRadius = 3.0f, const float HandleExtension = 2.0f, const bool bOuterHandle = true, const bool bInnerHandle = true, const bool bHandleOnLeft = false, const bool bDrawEntryArrow = true, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug draw a camera shape */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugCamera(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, float Scale = 10.0f, float FOVDeg = 30.0f, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw a trajectory of locations and directions */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "RelativeTransform"))
	static UE_API void DrawDebugTrajectory(const FDebugDrawer& Drawer, const TArray<FVector>& Locations, const TArray<FVector>& Directions, const FTransform& RelativeTransform = FTransform(), const FLinearColor Color = FLinearColor::Red, const float DrawArrowLength = 100.0f, const float PointRadius = 5.0f, const float ArrowHeadScale = 1.0f, const float Thickness = 0.0f, const int32 Segments = 9, const float VerticalOffset = 2.0f, const bool bDepthTest = true);
	static UE_API void DrawDebugTrajectoryFromArrayViews(const FDebugDrawer& Drawer, const TArrayView<const FVector> Locations, const TArrayView<const FVector> Directions, const FTransform& RelativeTransform = FTransform(), const FLinearColor Color = FLinearColor::Red, const float DrawArrowLength = 100.0f, const float PointRadius = 5.0f, const float ArrowHeadScale = 1.0f, const float Thickness = 0.0f, const int32 Segments = 9, const float VerticalOffset = 2.0f, const bool bDepthTest = true);

	/** Debug Draw a transform trajectory */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly))
	static UE_API void DrawDebugTransformTrajectory(const FDebugDrawer& Drawer, UPARAM(ref) const FTransformTrajectory& TransformTrajectory, const FLinearColor Color = FLinearColor::Red, const float Radius = 5.0f, const float Thickness = 0.0f, const float VerticalOffset = 2.0f, const bool bDepthTest = true);

	/** Draws a trajectory in the style of trajectory drawing in persona */
	static UE_API void DrawDebugRangeTrajectoryArrayView(
		const FDebugDrawer& Drawer,
		const TArrayView<const FVector> TrajectoryLocations,
		const TArrayView<const FQuat4f> TrajectoryRotations,
		const FVector& ForwardVector,
		const bool bDrawOrientations,
		const bool bDrawStartingAtOrigin,
		const FVector& OriginOffset,
		const bool bDepthTest = true);

	/** Draws a flat 2d motif representing mover position and rotation */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation"))
	static UE_API void DrawDebugMoverOrientation(const FDebugDrawer& Drawer, const FVector& Location, const FRotator& Rotation, const FVector ForwardVector = FVector::ForwardVector, const float Scale = 30.0f, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);

public: // Poses / Skeletons

	/** Debug Draw a pose made up of bone locations and velocities */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "RelativeTransform"))
	static UE_API void DrawDebugPose(const FDebugDrawer& Drawer, const TArray<FVector>& BoneLocations, const TArray<FVector>& BoneLinearVelocities, const FTransform& RelativeTransform = FTransform(), const FLinearColor Color = FLinearColor::Red, const float DrawVelocityLineScale = 1.0f, const float Thickness = 0.0f, const bool bDepthTest = true);
	static UE_API void DrawDebugPoseFromArrayViews(const FDebugDrawer& Drawer, const TArrayView<const FVector> BoneLocations, const TArrayView<const FVector> BoneLinearVelocities, const FTransform& RelativeTransform = FTransform(), const FLinearColor Color = FLinearColor::Red, const float DrawVelocityLineScale = 1.0f, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Draws a skeleton made up of the given bone transforms */
	static UE_API void DrawDebugSkeletonArrayView(
		const FDebugDrawer& Drawer,
		const FVector RootLocation,
		const TArrayView<const FVector> BoneLocations,
		const TArrayView<const FQuat4f> BoneRotations,
		const TArrayView<const FVector3f> BoneScales,
		const TArrayView<const int32> BoneIndices,
		const FReferenceSkeleton& ReferenceSkeleton,
		const FLinearColor& Color,
		const float BoneDrawSize);

	/** Draws a simple skeleton made up of the given bone locations */
	static UE_API void DrawDebugSimpleSkeletonArrayView(
		const FDebugDrawer& Drawer,
		const TArrayView<const FVector> BoneLocations,
		const TArrayView<const int32> BoneIndices,
		const TArrayView<const int32> BoneParents,
		const FLinearColor& Color,
		const float Thickness = 0.0f,
		const bool bDepthTest = false);

	/** Draws lines representing bone velocities */
	static UE_API void DrawDebugBoneVelocitiesArrayView(
		const FDebugDrawer& Drawer,
		const TArrayView<const FVector> BoneLocations,
		const TArrayView<const FVector3f> BoneVelocities,
		const TArrayView<const int32> BoneIndices,
		const FLinearColor& Color,
		const float Scale = 100.0f,
		const float Thickness = 0.0f,
		const bool bDepthTest = false);

	/** Draws capsules for a skeleton */
	static UE_API void DrawDebugSkeletonCapsulesArrayView(
		const FDebugDrawer& Drawer,
		const TArrayView<const FVector> BoneLocations,
		const TArrayView<const FQuat4f> BoneRotations,
		const TArrayView<const FVector3f> BoneLocalLocations,
		const TArrayView<const int32> BoneIndices,
		const TArrayView<const int32> BoneParents,
		const float MinCapsuleRadius = 1.0f,
		const float MaxCapsuleRadius = 10.0f,
		const FLinearColor Color = FLinearColor::Red,
		const float Thickness = 0.0f,
		const int32 Segments = 9,
		const bool bDepthTest = true);

public: // Text

	/** Get the number of line segments required to draw debug string. */
	static UE_API int32 DrawDebugStringViewSegmentNum(const FStringView String, const bool bMonospaced = true);

	/** Get the dimensions of a draw debug string. Useful for aligning or centering text. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "String"))
	static UE_API FVector DrawDebugStringDimensions(const FString& String, const float Scale = 10.0f, const bool bMonospaced = true);
	static UE_API FVector DrawDebugStringViewDimensions(const FStringView String, const float Scale = 10.0f, const bool bMonospaced = true);

	/** Get the dimensions of a draw debug text. Useful for aligning or centering text. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Text"))
	static UE_API FVector DrawDebugTextDimensions(const FText& Text, const float Scale = 10.0f, const bool bMonospaced = true);

	/** Get the dimensions of a draw debug name. Useful for aligning or centering text. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Name"))
	static UE_API FVector DrawDebugNameDimensions(const FName& Name, const float Scale = 10.0f, const bool bMonospaced = true);

	/** Debug Draw a string. Will only render ASCII characters. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "String, Location, Rotation"))
	static UE_API void DrawDebugString(const FDebugDrawer& Drawer, const FString& String, const FVector& Location, const FRotator& Rotation, const float Scale = 10.0f, const bool bMonospaced = true, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);
	static UE_API void DrawDebugStringView(const FDebugDrawer& Drawer, const FStringView String, const FVector& Location, const FRotator& Rotation, const float Scale = 10.0f, const bool bMonospaced = true, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw a name */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Name, Location, Rotation"))
	static UE_API void DrawDebugName(const FDebugDrawer& Drawer, const FName& Name, const FVector& Location, const FRotator& Rotation, const float Scale = 10.0f, const bool bMonospaced = true, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);

	/** Debug Draw some text. Will only render ASCII characters. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Text, Location, Rotation"))
	static UE_API void DrawDebugText(const FDebugDrawer& Drawer, const FText& Text, const FVector& Location, const FRotator& Rotation, const float Scale = 10.0f, const bool bMonospaced = true, const FLinearColor Color = FLinearColor::Red, const float Thickness = 0.0f, const bool bDepthTest = true);

public: // Visual Logger Text

	/** Debug Draw a string to the visual logger. Will do nothing if not using a VisualLoggerDrawer. Will not display on-screen during recording. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "String, Location"))
	static UE_API void DrawDebugVisualLoggerString(const FDebugDrawer& Drawer, const FString& String, const FVector& Location, const FLinearColor Color = FLinearColor::Red);
	static UE_API void DrawDebugVisualLoggerStringView(const FDebugDrawer& Drawer, const FStringView String, const FVector& Location, const FLinearColor Color = FLinearColor::Red);

	/** Debug Draw a name to the visual logger. Will do nothing if not using a VisualLoggerDrawer. Will not display on-screen during recording. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Name, Location"))
	static UE_API void DrawDebugVisualLoggerName(const FDebugDrawer& Drawer, const FName& Name, const FVector& Location, const FLinearColor Color = FLinearColor::Red);

	/** Debug Draw some text to the visual logger. Will do nothing if not using a VisualLoggerDrawer. Will not display on-screen during recording. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Text, Location"))
	static UE_API void DrawDebugVisualLoggerText(const FDebugDrawer& Drawer, const FText& Text, const FVector& Location, const FLinearColor Color = FLinearColor::Red);


public: // Graphs

	/** Debug Draw a simple graph. */
	UFUNCTION(BlueprintCallable, Category = "Draw Debug Library", meta = (DevelopmentOnly, AutoCreateRefTerm = "Location, Rotation, Title, XaxisLabel, YaxisLabel"))
	static UE_API void DrawDebugGraph(
		const FDebugDrawer& Drawer,
		const FVector& Location,
		const FRotator& Rotation,
		const TArray<float>& Xvalues,
		const TArray<float>& Yvalues,
		const float Xmin = 0.0f,
		const float Xmax = 1.0f,
		const float Ymin = 0.0f,
		const float Ymax = 1.0f,
		const float XaxisLength = 100.0f,
		const float YaxisLength = 100.0f,
		const FString& Title = TEXT(""),
		const FString& XaxisLabel = TEXT(""),
		const FString& YaxisLabel = TEXT(""),
		const float TextScale = 10.0f,
		const FLinearColor Color = FLinearColor::Red,
		const float AxisThickness = 1.0f,
		const float LineThickness = 0.0f,
		const float TextThickness = 0.0f,
		const bool bDepthTest = true);

	static UE_API void DrawDebugGraphView(
		const FDebugDrawer& Drawer,
		const FVector& Location,
		const FRotator& Rotation,
		const TArrayView<const float> Xvalues,
		const TArrayView<const float> Yvalues,
		const float Xmin = 0.0f,
		const float Xmax = 1.0f,
		const float Ymin = 0.0f,
		const float Ymax = 1.0f,
		const float XaxisLength = 100.0f,
		const float YaxisLength = 100.0f,
		const FStringView Title = TEXT(""),
		const FStringView XaxisLabel = TEXT(""),
		const FStringView YaxisLabel = TEXT(""),
		const float TextScale = 10.0f,
		const FLinearColor Color = FLinearColor::Red,
		const float AxisThickness = 1.0f,
		const float LineThickness = 0.0f,
		const float TextThickness = 0.0f,
		const bool bDepthTest = true);
};

#undef UE_API


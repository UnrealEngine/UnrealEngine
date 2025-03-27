// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Math/MathFwd.h"
#include "Containers/Array.h"
#include "DynamicMesh/DynamicMesh3.h"

class IDataflowDebugDrawInterface
{
public:

	virtual ~IDataflowDebugDrawInterface() = default;

	// State management
	DATAFLOWCORE_API virtual void SetColor(const FLinearColor& InColor) = 0;
	DATAFLOWCORE_API virtual void SetPointSize(float Size) = 0;
	DATAFLOWCORE_API virtual void SetLineWidth(double Width) = 0;
	DATAFLOWCORE_API virtual void SetWireframe(bool bInWireframe) = 0;
	DATAFLOWCORE_API virtual void SetShaded(bool bInShaded) = 0;
	DATAFLOWCORE_API virtual void SetTranslucent(bool bInShadedTranslucent) = 0;
	DATAFLOWCORE_API virtual void SetForegroundPriority() = 0;
	DATAFLOWCORE_API virtual void SetWorldPriority() = 0;
	DATAFLOWCORE_API virtual void ResetAllState() = 0;

	DATAFLOWCORE_API virtual void ReservePoints(int32 NumAdditionalPoints) = 0;
	DATAFLOWCORE_API virtual void DrawPoint(const FVector& Position) = 0;
	DATAFLOWCORE_API virtual void DrawLine(const FVector& Start, const FVector& End) const = 0;

	struct IDebugDrawMesh
	{
		virtual ~IDebugDrawMesh() = default;

		virtual int32 GetMaxVertexIndex() const = 0;
		virtual bool IsValidVertex(int32 VertexIndex) const = 0;
		virtual FVector GetVertexPosition(int32 VertexIndex) const = 0;
		virtual FVector GetVertexNormal(int32 VertexIndex) const = 0;

		virtual int32 GetMaxTriangleIndex() const = 0;
		virtual bool IsValidTriangle(int32 TriangleIndex) const = 0;
		virtual FIntVector3 GetTriangle(int32 TriangleIndex) const = 0;
	};

	DATAFLOWCORE_API virtual void DrawMesh(const IDebugDrawMesh& Mesh) const = 0;

	DATAFLOWCORE_API virtual void DrawBox(const FVector& Extents, const FQuat& Rotation, const FVector& Center, double UniformScale) const = 0;
	DATAFLOWCORE_API virtual void DrawSphere(const FVector& Center, double Radius) const = 0;
	DATAFLOWCORE_API virtual void DrawCapsule(const FVector& Center, const double& Radius, const double& HalfHeight, const FVector& XAxis, const FVector& YAxis, const FVector &ZAxis) const = 0;

	DATAFLOWCORE_API virtual void DrawOverlayText(const FString& InString) = 0;
	DATAFLOWCORE_API virtual FString GetOverlayText() const = 0;

	// TODO: More draw functions

};



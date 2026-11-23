// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Box.h"

namespace UE::Geometry { class FDynamicMesh3; }
namespace UE::Mutable::Private { struct FPrimitiveExpr; }


void BuildPrimitiveMesh(const UE::Mutable::Private::FPrimitiveExpr& Primitive, const FBox& UniverseBounds, UE::Geometry::FDynamicMesh3& OutMesh);

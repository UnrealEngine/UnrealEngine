// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"

class FLocalVertexFactory;
struct FModelVertex;
struct FStaticMeshVertexBuffers;

/** Fills the buffers from a model's vertices, with two texture coordinates; one placeholder vertex when there are none. */
void InitModelBuffers(FStaticMeshVertexBuffers& Buffers, TArray<FModelVertex>& Vertices);

/** Sets up a local vertex factory on a model's initialized buffers, on the rendering thread. */
void InitModelVF(FStaticMeshVertexBuffers& Buffers, FLocalVertexFactory* VertexFactory);

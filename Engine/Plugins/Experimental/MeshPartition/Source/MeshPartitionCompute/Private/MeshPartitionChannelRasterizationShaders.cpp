// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionChannelRasterizationShaders.h"

IMPLEMENT_GLOBAL_SHADER(FMegaMesh_DrawUVDomainVS, "/Plugin/MeshPartition/MeshPartitionMakeSectionChannels.usf", "MegaMeshDrawUVDomainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FMegaMesh_DrawUVDomainPS, "/Plugin/MeshPartition/MeshPartitionMakeSectionChannels.usf", "MegaMeshDrawUVDomainPS", SF_Pixel);

IMPLEMENT_GLOBAL_SHADER(FMegaMesh_BorderFillCS, "/Plugin/MeshPartition/MeshPartitionBorderFill.usf", "MainCS", SF_Compute);

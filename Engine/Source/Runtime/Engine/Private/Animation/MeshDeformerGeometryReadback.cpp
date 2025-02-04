// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/MeshDeformerGeometryReadback.h"
#include "MeshDescription.h"

FMeshDeformerGeometryReadbackRequest::~FMeshDeformerGeometryReadbackRequest()
{
	if (!bHandled)
	{
		if (MeshDescriptionCallback_AnyThread.IsSet())
		{
			// Signal to the requester that the request was not successfully fullfilled
			MeshDescriptionCallback_AnyThread(FMeshDescription());
		}
	}
}
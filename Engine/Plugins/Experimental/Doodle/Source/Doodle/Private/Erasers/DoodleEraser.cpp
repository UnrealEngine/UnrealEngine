// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Erasers/DoodleEraser.h"
#include "Serialization/Archive.h"

namespace UE::Doodle
{

void FDoodleErasers::Append(FDoodleErasers&& InOther)
{
	if (this == &InOther)
	{
		return;
	}

	Lines.Append(MoveTemp(InOther.Lines));
	FreeLines.Append(MoveTemp(InOther.FreeLines));
	Lassos.Append(MoveTemp(InOther.Lassos));
	Ellipses.Append(MoveTemp(InOther.Ellipses));
	Rectangles.Append(MoveTemp(InOther.Rectangles));
	Triangles.Append(MoveTemp(InOther.Triangles));
}

SIZE_T FDoodleErasers::GetAllocatedSize() const
{
	return Lines.GetAllocatedSize()
		+ FreeLines.GetAllocatedSize()
		+ Lassos.GetAllocatedSize()
		+ Ellipses.GetAllocatedSize()
		+ Rectangles.GetAllocatedSize()
		+ Triangles.GetAllocatedSize();
}

void FDoodleErasers::PostSerialize(const FArchive& Ar)
{
	if (!Ar.IsLoading())
	{
		return;
	}

	// Older saves keep the free line erasers in these arrays
	if (!Ids_DEPRECATED.IsEmpty())
	{
		FreeLines.ResetErasers(MoveTemp(Strokes_DEPRECATED), MoveTemp(Ids_DEPRECATED), PrimitiveIds_DEPRECATED, MoveTemp(BrushSizes_DEPRECATED), MoveTemp(Opacities_DEPRECATED), MoveTemp(Hardnesses_DEPRECATED));
		PrimitiveIds_DEPRECATED.Empty();
	}

	Lines.EnsureValidNum();
	FreeLines.EnsureValidNum();
	Lassos.EnsureValidNum();
	Ellipses.EnsureValidNum();
	Rectangles.EnsureValidNum();
	Triangles.EnsureValidNum();
}

} // UE::Doodle

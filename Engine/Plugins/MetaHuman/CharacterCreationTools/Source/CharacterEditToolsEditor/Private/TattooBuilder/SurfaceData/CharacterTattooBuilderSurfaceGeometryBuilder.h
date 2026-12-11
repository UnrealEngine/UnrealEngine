// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "TattooBuilder/SurfaceData/CharacterTattooBuilderSurfaceDataBuilder.h"

class UCharacterTattooBuilderSurfaceData;
class USkeletalMesh;

namespace UE::CharacterEditToolsEditor::Tattoo
{
	/** Editor-only builder of UCharacterTattooBuilderSurfaceData skin geometry, using surface_stamp.Surface and skin_binding inputs. */
	class FCharacterTattooBuilderSurfaceGeometryBuilder
	{
	public:
		/** Weld vertex coordinates using round(v*1e4). */
		static constexpr double WeldScale = 1e4;

		/** Reads LOD InLOD section InSection of InMesh's render data and fills the skin geometry fields of OutData (keeps the transfer fields). */
		static bool Build(TNotNull<const USkeletalMesh*> InMesh, int32 InLOD, int32 InSection, TNotNull<UCharacterTattooBuilderSurfaceData*> OutData,
			FCharacterTattooBuilderSurfaceDataBuildReport& InOutReport, FText& OutError);

		/** sha256(_json([1, 'reference_cm', 0, MeshPath, ids, positions, normals, uv])) over corner-expanded arrays (FormatPythonFloat). */
		static FString ComputePrototypeRevision(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, const FString& InMeshPath);

		/**
		 * -DumpJson for an offline reference run: writes InData's geometry in the read_surface shape
		 * {mesh, ids, positions, normals, uv} per corner (FormatPythonFloat) to InFilePath. False with OutError when there is no geometry
		 * or the file can't be written.
		 */
		static bool WriteDumpJson(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, const FString& InMeshPath, const FString& InFilePath, FText& OutError);

		/** CompareContent result. */
		struct FContentComparison
		{
			/** Same skin content: a bijection of the vertices with bit-equal position, normal and UV0 (vertices with equal attributes are interchangeable), and equal triangle sets (winding kept). */
			bool bEquivalent = false;
			/** Equivalent and in the same order (vertices, Indices, RenderVertexIndices, TriangleIds). */
			bool bSameOrder = false;
			/** Equivalent: vertices whose RenderVertexIndices differ between the two (the DDC producer's render order). */
			int32 RemappedVertices = 0;
			/** Why not equivalent. */
			FString Reason;
		};

		/**
		 * Whether InBuilt is InExisting's skin geometry, possibly in another render order (another DDC producer's build of the
		 * same mesh). The stored revisions hash the order, so they are comparable only when bSameOrder.
		 */
		static FContentComparison CompareContent(TNotNull<const UCharacterTattooBuilderSurfaceData*> InExisting, TNotNull<const UCharacterTattooBuilderSurfaceData*> InBuilt);
	};
}

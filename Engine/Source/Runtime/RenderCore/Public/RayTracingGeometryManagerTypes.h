// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"

#if RHI_RAYTRACING

class IRayTracingGeometryManager;

namespace RayTracing
{
	struct FGeometryManagerHandle
	{
		FGeometryManagerHandle()
		{
		}

		bool IsNull() const
		{
			return Internal == INDEX_NONE;
		}

		inline friend uint32 GetTypeHash(const FGeometryManagerHandle& Handle)
		{
			return Handle.Internal;
		}

	protected:

		FGeometryManagerHandle(int32 InInternal)
			: Internal(InInternal)
		{
		}

		friend bool operator==(const FGeometryManagerHandle&, const FGeometryManagerHandle&) = default;

		int32 Internal = INDEX_NONE;

		friend class ::IRayTracingGeometryManager;
	};

	struct FGeometryHandle : public FGeometryManagerHandle
	{
		FGeometryHandle()
			: FGeometryManagerHandle()
		{
		}

		UE_DEPRECATED(5.8, "Use RayTracing::FGeometryHandle instead of int32.")
		FGeometryHandle(int32 InInternal)
			: FGeometryManagerHandle(InInternal)
		{
		}

		UE_DEPRECATED(5.8, "Use RayTracing::FGeometryHandle instead of int32.")
		bool operator==(int32 Handle) const
		{
			return Internal == Handle;
		}

		friend bool operator==(const FGeometryHandle&, const FGeometryHandle&) = default;
		bool operator==(const FGeometryManagerHandle&) const = delete;
	};

	struct FGeometryGroupHandle : public FGeometryManagerHandle
	{
		FGeometryGroupHandle()
			: FGeometryManagerHandle()
		{
		}

		UE_DEPRECATED(5.8, "Use RayTracing::FGeometryGroupHandle instead of int32.")
		FGeometryGroupHandle(int32 InInternal)
			: FGeometryManagerHandle(InInternal)
		{
		}

		UE_DEPRECATED(5.8, "Use RayTracing::FGeometryGroupHandle instead of int32.")
		bool operator==(int32 Handle) const
		{
			return Internal == Handle;
		}

		friend bool operator==(const FGeometryGroupHandle&, const FGeometryGroupHandle&) = default;
		bool operator==(const FGeometryManagerHandle&) const = delete;
	};

	struct FBuildRequestHandle : public FGeometryManagerHandle
	{
		FBuildRequestHandle()
			: FGeometryManagerHandle()
		{
		}

		UE_DEPRECATED(5.8, "Use RayTracing::FBuildRequestHandle instead of int32.")
		FBuildRequestHandle(int32 InInternal)
			: FGeometryManagerHandle(InInternal)
		{
		}

		UE_DEPRECATED(5.8, "Use RayTracing::FBuildRequestHandle instead of int32.")
		bool operator==(int32 Handle) const
		{
			return Internal == Handle;
		}

		friend bool operator==(const FBuildRequestHandle&, const FBuildRequestHandle&) = default;
		bool operator==(const FGeometryManagerHandle&) const = delete;
	};
}

#endif // RHI_RAYTRACING

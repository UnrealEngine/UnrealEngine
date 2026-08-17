// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"

#if RHI_RAYTRACING

class IRayTracingGeometryManager;
class FRayTracingScene;

namespace RayTracing
{
	struct FGeometryManagerHandle
	{
		FGeometryManagerHandle()
		{
		}

		bool IsNull() const
		{
			return Internal == UINT32_MAX;
		}

		inline friend uint32 GetTypeHash(const FGeometryManagerHandle& Handle)
		{
			return Handle.Internal;
		}

	protected:
		FGeometryManagerHandle(uint32 InInternal)
			: Internal(InInternal)
		{
		}

		friend bool operator==(const FGeometryManagerHandle&, const FGeometryManagerHandle&) = default;

		uint32 Internal = UINT32_MAX;

		friend class ::IRayTracingGeometryManager;
	};

	struct FGeometryHandle : public FGeometryManagerHandle
	{
		FGeometryHandle()
			: FGeometryManagerHandle()
		{
		}

		friend bool operator==(const FGeometryHandle&, const FGeometryHandle&) = default;
		bool operator==(const FGeometryManagerHandle&) const = delete;

	private:
		FGeometryHandle(uint32 InInternal)
			: FGeometryManagerHandle(InInternal)
		{
		}

		friend class ::IRayTracingGeometryManager;
		friend class ::FRayTracingScene;
	};

	struct FGeometryGroupHandle : public FGeometryManagerHandle
	{
		FGeometryGroupHandle()
			: FGeometryManagerHandle()
		{
		}

		friend bool operator==(const FGeometryGroupHandle&, const FGeometryGroupHandle&) = default;
		bool operator==(const FGeometryManagerHandle&) const = delete;

	private:
		FGeometryGroupHandle(uint32 InInternal)
			: FGeometryManagerHandle(InInternal)
		{
		}

		friend class ::IRayTracingGeometryManager;
	};

	struct FBuildRequestHandle : public FGeometryManagerHandle
	{
		FBuildRequestHandle()
			: FGeometryManagerHandle()
		{
		}

		friend bool operator==(const FBuildRequestHandle&, const FBuildRequestHandle&) = default;
		bool operator==(const FGeometryManagerHandle&) const = delete;

	private:
		FBuildRequestHandle(uint32 InInternal)
			: FGeometryManagerHandle(InInternal)
		{
		}

		friend class ::IRayTracingGeometryManager;
	};
}

#endif // RHI_RAYTRACING

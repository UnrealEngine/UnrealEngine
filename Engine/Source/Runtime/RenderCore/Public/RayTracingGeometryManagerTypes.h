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

	private:
		static constexpr uint32 IndexNumBits = 22;
		static constexpr uint32 IndexMask = (1u << IndexNumBits) - 1;
		static constexpr uint32 VersionMask = (1u << (32 - IndexNumBits)) - 1;

		uint32 GetIndex() const
		{
			return Internal & IndexMask;
		}

		uint32 GetVersion() const
		{
			return Internal >> IndexNumBits;
		}

		static uint32 Pack(uint32 Version, uint32 Index)
		{
			check(Version <= VersionMask && Index < IndexMask);
			return (Version << IndexNumBits) | (Index & IndexMask);
		}

		static uint32 GetNextVersion(uint32 Version)
		{
			return (Version + 1) & VersionMask;
		}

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

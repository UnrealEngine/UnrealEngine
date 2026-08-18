// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

// Header-only, engine-agnostic runtime for Vulkan struct (de)serialization. Depends only on
// the C standard headers and <vulkan/vulkan.h> — no Unreal headers.
//
// FVulkanArchiveContext is an ABSTRACT base. Each call site derives from it and implements
// the three primitives:
//   * Serialize(Data, Size) — write (save) or read (load) Size raw bytes.
//   * Alloc(Size, Alignment) — allocate storage used on load for pointer/array/string/blob/
//     pNext members. The returned memory need not be zeroed (the typed Alloc<T> helper
//     zeroes it). The derived class owns these allocations and frees them when it is
//     destroyed, so the reconstructed Vulkan struct graph is valid for the context's
//     lifetime.
//   * LogError(Message) — report a (de)serialization error. The derived class prints the
//     message appropriately for its platform (e.g. UE_LOGF in the engine, stderr in a
//     standalone service). Message is a null-terminated string only valid for the duration
//     of the call.
// The save/load direction is fixed at construction.
//
// The engine derives a context wrapping an FArchive; the PSO service derives one wrapping a
// std::vector. Call sites override Serialize() and Alloc(); everything else is built on them.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "vulkan/vulkan.h" // VkShaderStageFlagBits for the shader-code slots

class FVulkanArchiveContext
{
public:
	explicit FVulkanArchiveContext(bool bInSaving) : bSaving(bInSaving) {}
	virtual ~FVulkanArchiveContext() = default;

	bool IsSaving() const { return bSaving; }
	bool IsLoading() const { return !bSaving; }

	// Primitives — implemented by the derived call-site class.
	virtual void Serialize(void* Data, size_t Size) = 0;
	virtual void* Alloc(size_t Size, size_t Alignment) = 0;
	// Report a (de)serialization error. Implementations print the message appropriately for
	// their platform; it is only valid for the duration of the call.
	virtual void LogError(const char* Message) = 0;

	// Convenience helpers built on the primitives.
	template <typename T>
	void SerializePod(T& V) { Serialize(&V, sizeof(T)); }

	template <typename T>
	void SerializePodValue(T& V) { Serialize(&V, sizeof(T)); }

	void SerializeBytes(void* Data, size_t Size) { Serialize(Data, Size); }

	template <typename T>
	T* Alloc(uint32_t Count = 1)
	{
		void* Mem = Alloc(sizeof(T) * Count, alignof(T));
		memset(Mem, 0, sizeof(T) * Count);
		return reinterpret_cast<T*>(Mem);
	}

	// --- Shader code slots -----------------------------------------------------------------
	// SPIR-V blobs are large, so shader code never travels through the archive at all —
	// VkShaderModuleCreateInfo is deliberately NOT part of the serialized closure. Instead
	// the caller fills these slots manually on both sides (out-of-band transport), keyed by
	// shader stage. The slot index for each stage is HARDCODED to match ShaderStage::EStage
	// in VulkanRHI's VulkanCommon.h (not included here — this header is engine-agnostic):
	// Vertex=0, Pixel=1, Geometry=2, Mesh=3, Task=4 for graphics; Compute=0; RayGen=0,
	// RayMiss=1, RayHitGroup=2, RayCallable=3. As in EStage, the index spaces for different
	// pipeline bind points (graphics/compute/ray tracing) overlap — a context holds the
	// code for a single pipeline. The context does not own the code memory; the caller
	// keeps it alive for the context's lifetime.
	static constexpr uint32_t MaxShaderCodeSlots = 5; // ShaderStage::NumGraphicsStages
	
	// Hardcoded stage -> slot mapping (see the table above). Returns MaxShaderCodeSlots
	// (an invalid slot) for stages with no EStage counterpart (e.g. tessellation).
	static constexpr uint32_t ShaderStageToCodeSlot(VkShaderStageFlagBits Stage)
	{
		switch (Stage)
		{
		case VK_SHADER_STAGE_VERTEX_BIT:           return 0; // ShaderStage::Vertex
		case VK_SHADER_STAGE_FRAGMENT_BIT:         return 1; // ShaderStage::Pixel
		case VK_SHADER_STAGE_GEOMETRY_BIT:         return 2; // ShaderStage::Geometry
		case VK_SHADER_STAGE_MESH_BIT_EXT:         return 3; // ShaderStage::Mesh
		case VK_SHADER_STAGE_TASK_BIT_EXT:         return 4; // ShaderStage::Task
		case VK_SHADER_STAGE_COMPUTE_BIT:          return 0; // ShaderStage::Compute
		case VK_SHADER_STAGE_RAYGEN_BIT_KHR:       return 0; // ShaderStage::RayGen
		case VK_SHADER_STAGE_MISS_BIT_KHR:         return 1; // ShaderStage::RayMiss
		case VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR:  return 2; // ShaderStage::RayHitGroup
		case VK_SHADER_STAGE_ANY_HIT_BIT_KHR:      return 2; // ShaderStage::RayHitGroup
		case VK_SHADER_STAGE_INTERSECTION_BIT_KHR: return 2; // ShaderStage::RayHitGroup
		case VK_SHADER_STAGE_CALLABLE_BIT_KHR:     return 3; // ShaderStage::RayCallable
		default:                                   return MaxShaderCodeSlots;
		}
	}

	void SetShaderCode(VkShaderStageFlagBits Stage, const uint32_t* Code)
	{
		const uint32_t Slot = ShaderStageToCodeSlot(Stage);
		if (Slot >= MaxShaderCodeSlots)
		{
			LogError("FVulkanArchiveContext::SetShaderCode: shader stage has no code slot");
			return;
		}
		ShaderCodeSlots[Slot] = Code;
	}

	// Code for a stage, or null if that stage's slot was never filled. An unmapped stage is
	// reported through LogError.
	const uint32_t* GetShaderCode(VkShaderStageFlagBits Stage)
	{
		const uint32_t Slot = ShaderStageToCodeSlot(Stage);
		if (Slot >= MaxShaderCodeSlots)
		{
			LogError("FVulkanArchiveContext::GetShaderCode: shader stage has no code slot");
			return nullptr;
		}
		return ShaderCodeSlots[Slot];
	}

private:
	const bool bSaving;
	const uint32_t* ShaderCodeSlots[MaxShaderCodeSlots] = {};
};

namespace VulkanArchive
{
	// Presence of a counted array is independent of its count: an optional array can be
	// null while its count member is non-zero (e.g. VkPipelineViewportStateCreateInfo's
	// pViewports/pScissors under dynamic viewport/scissor state, or pResolveAttachments).
	// Serialize an explicit presence flag rather than inferring it from Count==0, so a
	// null-with-nonzero-count array round-trips and never dereferences null on save.
	template <typename T>
	void SerializePodArray(FVulkanArchiveContext& Ctx, const T*& Ptr, uint32_t Count)
	{
		uint8_t bPresent = (Ctx.IsSaving() && Ptr != nullptr && Count > 0) ? 1 : 0;
		Ctx.SerializePod(bPresent);
		if (!bPresent) { Ptr = nullptr; return; }
		if (Ctx.IsLoading()) { Ptr = Ctx.Alloc<T>(Count); }
		Ctx.SerializeBytes(const_cast<T*>(Ptr), sizeof(T) * Count);
	}

	template <typename T>
	void SerializeStructArray(FVulkanArchiveContext& Ctx, const T*& Ptr, uint32_t Count)
	{
		uint8_t bPresent = (Ctx.IsSaving() && Ptr != nullptr && Count > 0) ? 1 : 0;
		Ctx.SerializePod(bPresent);
		if (!bPresent) { Ptr = nullptr; return; }
		if (Ctx.IsLoading()) { Ptr = Ctx.Alloc<T>(Count); }
		T* Mutable = const_cast<T*>(Ptr);
		for (uint32_t I = 0; I < Count; ++I) { Ctx << Mutable[I]; }
	}

	template <typename T>
	void SerializeOptional(FVulkanArchiveContext& Ctx, const T*& Ptr)
	{
		uint8_t bPresent = (Ctx.IsSaving() && Ptr != nullptr) ? 1 : 0;
		Ctx.SerializePod(bPresent);
		if (!bPresent) { Ptr = nullptr; return; }
		if (Ctx.IsLoading()) { Ptr = Ctx.Alloc<T>(1); }
		Ctx << *const_cast<T*>(Ptr);
	}

	// Optional pointer to a single POD/enum scalar (e.g. pDepthInputAttachmentIndex).
	template <typename T>
	void SerializeOptionalPod(FVulkanArchiveContext& Ctx, const T*& Ptr)
	{
		uint8_t bPresent = (Ctx.IsSaving() && Ptr != nullptr) ? 1 : 0;
		Ctx.SerializePod(bPresent);
		if (!bPresent) { Ptr = nullptr; return; }
		if (Ctx.IsLoading()) { Ptr = Ctx.Alloc<T>(1); }
		Ctx.SerializePod(*const_cast<T*>(Ptr));
	}

	// Member whose array length is not evaluable at codegen time (latexmath): never
	// serialized, set null on load. A non-null value on save is dropped — reported through
	// LogError(DroppedMessage). Used only for
	// VkPipelineMultisampleStateCreateInfo.pSampleMask, which the engine always leaves null.
	template <typename T>
	void SerializeSkippedArray(FVulkanArchiveContext& Ctx, const T*& Ptr, const char* DroppedMessage)
	{
		if (Ctx.IsSaving() && Ptr != nullptr) { Ctx.LogError(DroppedMessage); }
		if (Ctx.IsLoading()) { Ptr = nullptr; }
	}

	inline void SerializeString(FVulkanArchiveContext& Ctx, const char*& Str)
	{
		uint32_t Length = (Ctx.IsSaving() && Str != nullptr) ? (uint32_t)(strlen(Str) + 1) : 0;
		Ctx.SerializePod(Length);
		if (Length == 0) { Str = nullptr; return; }
		if (Ctx.IsLoading()) { Str = Ctx.Alloc<char>(Length); }
		Ctx.SerializeBytes(const_cast<char*>(Str), Length);
	}

	// Array of `Count` null-terminated C strings (const char* const*), e.g.
	// VkInstanceCreateInfo.ppEnabledLayerNames. Presence is tracked like the other counted
	// arrays (null-with-nonzero-count round-trips); each element is (de)serialized as its own
	// string via SerializeString. Count is a sibling member restored before this call.
	inline void SerializeStringArray(FVulkanArchiveContext& Ctx, const char* const*& Ptr, uint32_t Count)
	{
		uint8_t bPresent = (Ctx.IsSaving() && Ptr != nullptr && Count > 0) ? 1 : 0;
		Ctx.SerializePod(bPresent);
		if (!bPresent) { Ptr = nullptr; return; }
		const char** Arr;
		if (Ctx.IsLoading()) { Arr = Ctx.Alloc<const char*>(Count); Ptr = Arr; }
		else { Arr = const_cast<const char**>(Ptr); }
		for (uint32_t I = 0; I < Count; ++I) { SerializeString(Ctx, Arr[I]); }
	}

	inline void SerializeBlob(FVulkanArchiveContext& Ctx, const void*& Data, size_t Size)
	{
		if (Size == 0) { Data = nullptr; return; }
		if (Ctx.IsLoading()) { Data = Ctx.Alloc<uint8_t>((uint32_t)Size); }
		Ctx.SerializeBytes(const_cast<void*>(Data), Size);
	}
}

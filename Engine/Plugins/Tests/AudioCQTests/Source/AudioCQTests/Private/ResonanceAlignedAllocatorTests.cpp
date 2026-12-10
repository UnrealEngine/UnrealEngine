// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Resonance Audio only builds for Android, iOS, Linux, Mac and Win64. Guarding the includes
// as well keeps the plugin's private headers off the include path everywhere else.
#include "HAL/Platform.h"
#define UE_TEST_RESONANCE_ALIGNED_ALLOCATOR (PLATFORM_ANDROID || PLATFORM_IOS || PLATFORM_LINUX || PLATFORM_MAC || PLATFORM_WINDOWS)

#if WITH_DEV_AUTOMATION_TESTS && UE_TEST_RESONANCE_ALIGNED_ALLOCATOR

#include "CoreMinimal.h"
#include "CQTest.h"
#include "Templates/AlignmentTemplates.h"

#include <cstddef>
#include <memory>
#include <type_traits>
#include <vector>

THIRD_PARTY_INCLUDES_START
#include "base/aligned_allocator.h"
#include "base/constants_and_types.h"
THIRD_PARTY_INCLUDES_END

// AlignedAllocator derives from std::allocator and overrides allocate/deallocate but not
// allocate_at_least. Under C++23 std::vector allocates via allocator_traits::allocate_at_least,
// which resolves to the inherited std::allocator one, so allocation comes from ::operator new
// while deallocation still runs AllignedFree - which frees a back-pointer AllignedMalloc never
// wrote.

namespace ResonanceAlignedAllocatorTestHelpers
{
	// Same instantiations AudioBuffer uses for its sample storage.
	using FFloatAllocator = vraudio::AlignedAllocator<float, vraudio::kMemoryAlignmentBytes>;
	using FAlignedFloatVector = std::vector<float, FFloatAllocator>;

	static constexpr size_t NumFrames = 512;
	static constexpr size_t NumChannels = 2;
} // namespace ResonanceAlignedAllocatorTestHelpers

TEST_CLASS(ResonanceAlignedAllocatorTests, "Audio.ResonanceAudio.AlignedAllocator")
{
	using FFloatAllocator = ResonanceAlignedAllocatorTestHelpers::FFloatAllocator;
	using FAlignedFloatVector = ResonanceAlignedAllocatorTestHelpers::FAlignedFloatVector;

	// Control: the allocator's own allocate/deallocate pair is matched.
	TEST_METHOD(Allocate_ReturnsSimdAlignedMemory)
	{
		TestCommandBuilder.Do([this]()
		{
			const size_t NumFloats = ResonanceAlignedAllocatorTestHelpers::NumFrames;

			FFloatAllocator Allocator;
			float* Data = Allocator.allocate(NumFloats);

			ASSERT_THAT(IsNotNull(Data));
			ASSERT_THAT(IsTrue(IsAligned(Data, vraudio::kMemoryAlignmentBytes)));

			Allocator.deallocate(Data, NumFloats);
		});
	}

	// Inheriting std::allocator hands AlignedAllocator an allocate_at_least that
	// allocator_traits prefers over AlignedAllocator::allocate, so AllignedMalloc stops
	// running while AllignedFree still does. Checked structurally rather than by probing
	// alignment: ::operator new goes to mimalloc, which returns 64-byte aligned blocks, so
	// the two paths are indistinguishable at runtime without freeing one of them.
	TEST_METHOD(AlignedAllocator_DoesNotInheritStdAllocator)
	{
		TestCommandBuilder.Do([this]()
		{
			constexpr bool bInheritsStdAllocator = std::is_base_of_v<std::allocator<float>, FFloatAllocator>;
			ASSERT_THAT(IsFalse(bInheritsStdAllocator, TEXT("AlignedAllocator inherits std::allocator, so allocation and deallocation can resolve to different allocators")));
		});
	}

	// Mirrors AudioBuffer::InitChannelViews(). With the mismatch present this crashes in
	// free() during the vector's destructor rather than failing.
	TEST_METHOD(AlignedFloatVector_ResizeAndDestroy_DoesNotMismatchAllocators)
	{
		TestCommandBuilder.Do([this]()
		{
			const size_t NumSamples = ResonanceAlignedAllocatorTestHelpers::NumChannels * ResonanceAlignedAllocatorTestHelpers::NumFrames;

			FAlignedFloatVector Data;
			Data.resize(NumSamples);

			ASSERT_THAT(IsTrue(IsAligned(Data.data(), vraudio::kMemoryAlignmentBytes)));
			ASSERT_THAT(AreEqual(NumSamples, Data.size()));

			for (size_t Index = 0; Index < NumSamples; ++Index)
			{
				Data[Index] = static_cast<float>(Index);
			}
		});
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && UE_TEST_RESONANCE_ALIGNED_ALLOCATOR

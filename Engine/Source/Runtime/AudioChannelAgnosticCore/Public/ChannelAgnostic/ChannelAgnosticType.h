// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DSP/AlignedBuffer.h"
#include "DSP/AudioBufferLifetime.h"
#include "DSP/MultiMono.h"
#include "HAL/Platform.h"
#include "Templates/RetainedRef.h"
#include "TypeFamily/ChannelTypeFamily.h"

#define UE_API AUDIOCHANNELAGNOSTICCORE_API

namespace Audio
{
	class FChannelTypeFamily;

	PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	
	class FChannelAgnosticType
	{
	public:
		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API explicit FChannelAgnosticType(const TRetainedRef<const FChannelTypeFamily> InType, const int32 InNumFrames, FAudioBufferTable* InTable = nullptr);

		/**
		 * 
		 * @param InType 
		 * @param InNumFrames 
		 * @param InNumChannels 
		 * @param InAllocator 
		 */
		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API explicit FChannelAgnosticType(const TRetainedRef<const FChannelTypeFamily> InType, const int32 InNumFrames, const int32 InNumChannels, FAudioBufferTable* InTable = nullptr);
	
		FChannelAgnosticType(const FChannelAgnosticType& Other) = delete;
		FChannelAgnosticType& operator=(const FChannelAgnosticType& Other) = delete;

		FChannelAgnosticType(FChannelAgnosticType&& Other) = default;
		FChannelAgnosticType& operator=(FChannelAgnosticType&& Other) = default;

		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		[[nodiscard]]
		int32 NumFrames() const { return NumFramesPrivate; }

		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		[[nodiscard]]
		int32 NumChannels() const { return NumChannelsPrivate; }
		
		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		[[nodiscard]]
		UE_API TArrayView<const float> GetChannel(const int32 InChannelIndex) const;

		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		[[nodiscard]]
		UE_API TArrayView<float> GetOrCreateChannel(const int32 InChannelIndex);

		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API bool IsA(const FChannelAgnosticType& InOther) const;
		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API bool IsA(const FName& InTypeName) const;
		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API const FName& GetTypeName() const;
		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		const FChannelTypeFamily& GetType() const { return *Type; }

		UE_EXPERIMENTAL(6.0,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API bool ForwardChannelFrom(const FChannelAgnosticType& InSource, const int32 InSourceChannelIndex, const int32 InDestChannelIndex);

		UE_EXPERIMENTAL(6.0,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API void SetAudioBufferTable(FAudioBufferTable* InTable);

		UE_EXPERIMENTAL(6.0,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API void GatherHandlesForRead(TStackAudioBufferHandles<>& OutHandles) const;

		UE_EXPERIMENTAL(6.0,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API void GatherHandlesForWrite(TStackAudioBufferWriteHandles<>& OutHandles);

		// Empty for an absent channel. Templated on the allocator since clang won't deduce TInlineAllocator's uint32 count.
		template<typename AllocatorType>
		UE_EXPERIMENTAL(6.0,"AudioChannelAgnosticCore is experimental and in flux")
		void GatherChannelViews(TArray<TArrayView<const float>, AllocatorType>& OutViews) const
		{
			OutViews.Reset(NumChannelsPrivate);
			for (int32 Index = 0; Index < NumChannelsPrivate; ++Index)
			{
				const bool bHasRow = Table != nullptr && ChannelHandles.IsValidIndex(Index);
				OutViews.Add(bHasRow ? Table->GetView(ChannelHandles[Index]) : TArrayView<const float>());
			}
		}

		// Releases every channel's row, so a view taken before this no longer points at this value's samples.
		UE_EXPERIMENTAL(5.8,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API void Zero();

		// Every channel released or never written, so a node reading it can leave its own output absent.
		UE_EXPERIMENTAL(6.0,"AudioChannelAgnosticCore is experimental and in flux")
		[[nodiscard]]
		bool IsFullyAbsent() const
		{
			for (int32 Index = 0; Index < NumChannelsPrivate; ++Index)
			{
				if (Table != nullptr && ChannelHandles.IsValidIndex(Index) && !Table->GetView(ChannelHandles[Index]).IsEmpty())
				{
					return false;
				}
			}
			return true;
		}

		
	protected:
		[[nodiscard]] const FAudioBufferHandle& GetChannelHandle(const int32 InChannelIndex) const
		{
			check(Table != nullptr);
			check(InChannelIndex >= 0 && InChannelIndex < NumChannelsPrivate);
			return ChannelHandles[InChannelIndex];
		}

		[[nodiscard]] FAudioBufferHandle& GetMutableChannelHandle(const int32 InChannelIndex)
		{
			check(Table != nullptr);
			check(InChannelIndex >= 0 && InChannelIndex < NumChannelsPrivate);
			return ChannelHandles[InChannelIndex];
		}

		[[nodiscard]] FAudioBufferTable* GetTable() const
		{
			return Table;
		}

	public:
		// Applies to every channel. The handles already exist, so they are updated in place.
		UE_EXPERIMENTAL(6.0,"AudioChannelAgnosticCore is experimental and in flux")
		void SetPredictedConsumers(const int32 InPredictedConsumers)
		{
			PredictedConsumers = InPredictedConsumers;
			for (FAudioBufferHandle& Handle : ChannelHandles)
			{
				FAudioBufferTable::SetPredictedConsumers(Handle, InPredictedConsumers);
			}
		}

		UE_EXPERIMENTAL(6.0,"AudioChannelAgnosticCore is experimental and in flux")
		[[nodiscard]] int32 GetPredictedConsumers() const
		{
			return PredictedConsumers;
		}

		// One consumer has run. Counts off every channel it was handed, read or not.
		UE_EXPERIMENTAL(6.0,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API void NotifyConsumerFinished() const;

		// The host reads this output after execute, so its row survives RecycleAllRows(KeepRetained); the next RecycleAllRows frees it. Covers every channel's row.
		UE_EXPERIMENTAL(6.0,"AudioChannelAgnosticCore is experimental and in flux")
		UE_API void SetRetained(const bool bInRetained = true);

	private:
		friend class FChannelAgnosticUtils;

		void BindChannelHandles();

		TArray<FAudioBufferHandle> ChannelHandles;

		FAudioBufferTable* Table = nullptr;

		int32 PredictedConsumers = 0;

		bool bRetained = false;

		const FChannelTypeFamily* Type = nullptr;	// Keep this as pointer internally for easy of copying.
		int32 NumFramesPrivate = 0;
		int32 NumChannelsPrivate = 0;
	};

	PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
}

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChannelAgnostic/ChannelAgnosticType.h"
#include "TypeFamily/ChannelTypeFamily.h"

namespace Audio
{
	FChannelAgnosticType::FChannelAgnosticType(const TRetainedRef<const FChannelTypeFamily> InType, const int32 InNumFrames, FAudioBufferTable* InTable)
		: FChannelAgnosticType(InType, InNumFrames, InType.Get().NumChannels(), InTable)
	{
	}

	FChannelAgnosticType::FChannelAgnosticType(const TRetainedRef<const FChannelTypeFamily> InType, const int32 InNumFrames, const int32 InNumChannels, FAudioBufferTable* InTable)
		: Table(InTable)
		, Type(&InType.Get()) // FChannelTypeFamily objects are registry-owned with static lifetime; raw pointer is safe and enables copyability.
		, NumFramesPrivate(InNumFrames)
		, NumChannelsPrivate(InNumChannels)
	{
		check(Type);
		check(NumChannelsPrivate > 0);
		check(Type->NumChannels() == InNumChannels || (Type->NumChannels() == 0 && InNumChannels > 0));

		BindChannelHandles();
	}

	void FChannelAgnosticType::BindChannelHandles()
	{
		checkf(Table == nullptr || Table->GetNumFrames() == NumFramesPrivate,
			TEXT("Channel agnostic value of %d frames bound to a table whose rows are %d frames."),
			NumFramesPrivate, Table != nullptr ? Table->GetNumFrames() : 0);

		ChannelHandles.Reset();
		ChannelHandles.SetNum(NumChannelsPrivate);

		if (Table != nullptr)
		{
			for (int32 Index = 0; Index < NumChannelsPrivate; ++Index)
			{
				ChannelHandles[Index] = Table->CreateHandle(PredictedConsumers);
				Table->SetRetained(ChannelHandles[Index], bRetained);
			}
		}
	}

	void FChannelAgnosticType::SetRetained(const bool bInRetained)
	{
		bRetained = bInRetained;
		if (Table == nullptr)
		{
			return;
		}

		for (FAudioBufferHandle& Handle : ChannelHandles)
		{
			Table->SetRetained(Handle, bInRetained);
		}
	}

	void FChannelAgnosticType::NotifyConsumerFinished() const
	{
		if (Table == nullptr)
		{
			return;
		}

		for (const FAudioBufferHandle& Handle : ChannelHandles)
		{
			Table->NotifyConsumerFinished(Handle);
		}
	}

	TArrayView<const float> FChannelAgnosticType::GetChannel(const int32 InChannelIndex) const
	{
		check(InChannelIndex >= 0 && InChannelIndex < NumChannelsPrivate);

		if (Table == nullptr || !ChannelHandles.IsValidIndex(InChannelIndex))
		{
			return TArrayView<const float>();
		}

		return Table->GetView(ChannelHandles[InChannelIndex]);
	}

	TArrayView<float> FChannelAgnosticType::GetOrCreateChannel(const int32 InChannelIndex)
	{
		check(InChannelIndex >= 0 && InChannelIndex < NumChannelsPrivate);

		if (Table == nullptr || !ChannelHandles.IsValidIndex(InChannelIndex))
		{
			return TArrayView<float>();
		}

		return Table->GetOrCreateView(ChannelHandles[InChannelIndex]);
	}

	bool FChannelAgnosticType::IsA(const FChannelAgnosticType& InOther) const
	{
		check(Type);
		check(InOther.Type);
		return Type->IsA(InOther.Type);
	}

	bool FChannelAgnosticType::IsA(const FName& InTypeName) const
	{
		check(Type);
		return Type->IsA(InTypeName);
	}
	
	const FName& FChannelAgnosticType::GetTypeName() const
	{
		check(Type);
		return Type->GetName();
	}

	bool FChannelAgnosticType::ForwardChannelFrom(const FChannelAgnosticType& InSource, const int32 InSourceChannelIndex, const int32 InDestChannelIndex)
	{
		if (Table == nullptr || InSource.Table != Table)
		{
			return false;
		}

		check(InSourceChannelIndex >= 0 && InSourceChannelIndex < InSource.NumChannelsPrivate);
		check(InDestChannelIndex >= 0 && InDestChannelIndex < NumChannelsPrivate);

		Table->Forward(InSource.ChannelHandles[InSourceChannelIndex], ChannelHandles[InDestChannelIndex]);
		return true;
	}

	void FChannelAgnosticType::SetAudioBufferTable(FAudioBufferTable* InTable)
	{
		if (InTable == Table)
		{
			return;
		}

		Table = InTable;
		BindChannelHandles();
	}

	void FChannelAgnosticType::GatherHandlesForRead(TStackAudioBufferHandles<>& OutHandles) const
	{
		OutHandles.Reset();
		OutHandles.Reserve(ChannelHandles.Num());
		for (const FAudioBufferHandle& Handle : ChannelHandles)
		{
			OutHandles.Add(&Handle);
		}
	}

	void FChannelAgnosticType::GatherHandlesForWrite(TStackAudioBufferWriteHandles<>& OutHandles)
	{
		OutHandles.Reset();
		OutHandles.Reserve(ChannelHandles.Num());
		for (FAudioBufferHandle& Handle : ChannelHandles)
		{
			OutHandles.Add(&Handle);
		}
	}

	void FChannelAgnosticType::Zero()
	{
		if (Table != nullptr)
		{
			for (FAudioBufferHandle& Handle : ChannelHandles)
			{
				Table->Release(Handle);
			}
		}
	}
}

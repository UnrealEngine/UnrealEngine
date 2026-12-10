// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosTestHarness.h"

#include "HAL/IConsoleManager.h"
#include "Math/IntVector.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Templates/Function.h"

/** Network physics frame ratio tests: conversion between local and server frame numbers when a client steps its physics at a divisor of the
  * server's rate, and the way the network rewind histories send, fold and skip the server frames that fall between two local frames.
  * The ratio is a process-wide value: every test sets it through FScopedFrameRatio, which restores the previous value. */
namespace NetworkPhysicsFrameRatioTests
{
namespace
{
	using UE::NetworkPhysicsUtils::GetNetworkPhysicsFrameRatio;
	using UE::NetworkPhysicsUtils::IsServerFrameOnLocalFrame;
	using UE::NetworkPhysicsUtils::LocalToServerFrame;
	using UE::NetworkPhysicsUtils::ServerToLocalFrame;
	using UE::NetworkPhysicsUtils::SetNetworkPhysicsFrameRatio;

	/** Sets the frame ratio for one test and restores the previous ratio, so a failing test cannot leak it into the others. */
	class FScopedFrameRatio
	{
	public:
		explicit FScopedFrameRatio(const int32 Ratio)
			: SavedRatio(GetNetworkPhysicsFrameRatio())
		{
			SetNetworkPhysicsFrameRatio(Ratio);
		}

		~FScopedFrameRatio()
		{
			SetNetworkPhysicsFrameRatio(SavedRatio);
		}

		FScopedFrameRatio(const FScopedFrameRatio&) = delete;
		FScopedFrameRatio& operator=(const FScopedFrameRatio&) = delete;

	private:
		int32 SavedRatio;
	};

	/** Input data: a button merges as OR, an axis merges as the average, as documented on FNetworkPhysicsPayload::MergeData.
	  * NumMergedFrames counts the older frames folded into this one. */
	struct FTestInput : public FNetworkPhysicsPayload
	{
		bool bButton = false;
		float Axis = 0.0f;
		int32 NumMergedFrames = 0;

		virtual void MergeData(const FNetworkPhysicsPayload& FromData) override
		{
			const FTestInput& From = static_cast<const FTestInput&>(FromData);
			bButton = bButton || From.bButton;
			Axis = (Axis + From.Axis) * 0.5f;
			NumMergedFrames += From.NumMergedFrames + 1;
		}
	};

	/** State data: a state cannot be merged, NumMergedFrames shows if it was. */
	struct FTestState : public FNetworkPhysicsPayload
	{
		int32 Value = 0;
		int32 NumMergedFrames = 0;

		virtual void MergeData(const FNetworkPhysicsPayload& FromData) override
		{
			NumMergedFrames += static_cast<const FTestState&>(FromData).NumMergedFrames + 1;
		}
	};

	/** Sets np2.Resim.StartResimInsideFrame for one test and restores the previous value: it changes what a state history keeps. */
	class FScopedStartResimInsideFrame
	{
	public:
		explicit FScopedStartResimInsideFrame(const bool bValue)
			: Variable(IConsoleManager::Get().FindConsoleVariable(TEXT("np2.Resim.StartResimInsideFrame")))
		{
			REQUIRE(Variable);
			bSavedValue = Variable->GetBool();
			Variable->Set(bValue, ECVF_SetByCode);
		}

		~FScopedStartResimInsideFrame()
		{
			Variable->Set(bSavedValue, ECVF_SetByCode);
		}

		FScopedStartResimInsideFrame(const FScopedStartResimInsideFrame&) = delete;
		FScopedStartResimInsideFrame& operator=(const FScopedStartResimInsideFrame&) = delete;

	private:
		IConsoleVariable* Variable = nullptr;
		bool bSavedValue = false;
	};

	using FInputHistory = TNetRewindHistory<FTestInput>;
	using FStateHistory = TNetRewindHistory<FTestState>;

	constexpr int32 ReceiverHistorySize = 32;

	/** The record of a local frame in a history, nullptr when the history has no record for that frame */
	template<typename DataType>
	const DataType* FindRecord(const TNetRewindHistory<DataType>& History, const int32 LocalFrame)
	{
		const DataType& Data = History.GetDataHistoryConst()[History.GetFrameIndex(LocalFrame)];
		return Data.LocalFrame == LocalFrame ? &Data : nullptr;
	}

	/** The sent copy of a server frame: a client stepping slower than the server puts its copies in consecutive slots, not by frame */
	const FTestInput* FindSentCopy(const FInputHistory& SentData, const int32 ServerFrame)
	{
		for (const FTestInput& Data : SentData.GetDataHistoryConst())
		{
			if (Data.ServerFrame == ServerFrame && Data.LocalFrame == ServerFrame)
			{
				return &Data;
			}
		}
		return nullptr;
	}

	/** Input sent by the server for a server frame: the button is pressed on odd server frames, the axis is the server frame number. */
	FTestInput MakeServerInput(const int32 ServerFrame)
	{
		FTestInput Input;
		Input.ServerFrame = ServerFrame;
		Input.bButton = (ServerFrame % 2) != 0;
		Input.Axis = static_cast<float>(ServerFrame);
		return Input;
	}

	FTestState MakeServerState(const int32 ServerFrame)
	{
		FTestState State;
		State.ServerFrame = ServerFrame;
		State.Value = ServerFrame * 10;
		return State;
	}

	/** A batch of received data for consecutive server frames, as the physics thread gets it: the game thread has set LocalFrame to
	  * ServerFrame - TickOffset as the ordering key (FNetworkPhysicsDataCollection::UpdateLocalFrameFromServerFrame). */
	template<typename DataType>
	TNetRewindHistory<DataType> MakeReceivedBatch(const int32 FirstServerFrame, const int32 LastServerFrame, const int32 TickOffset, TFunctionRef<DataType(const int32)> MakeData)
	{
		TNetRewindHistory<DataType> Batch(LastServerFrame - FirstServerFrame + 1, /*bIsHistoryLocal*/ false);
		for (int32 ServerFrame = FirstServerFrame; ServerFrame <= LastServerFrame; ++ServerFrame)
		{
			DataType Data = MakeData(ServerFrame);
			Data.LocalFrame = ServerFrame - TickOffset;
			Batch.RecordData(ServerFrame - FirstServerFrame, &Data);
		}
		return Batch;
	}

	/** A client input history with one input per local frame in [FirstLocalFrame, LastLocalFrame], stamped like the component does it (PrepareFrame). */
	FInputHistory MakeClientInputHistory(const int32 FirstLocalFrame, const int32 LastLocalFrame, const int32 TickOffset)
	{
		FInputHistory History(ReceiverHistorySize, /*bIsHistoryLocal*/ true);
		for (int32 LocalFrame = FirstLocalFrame; LocalFrame <= LastLocalFrame; ++LocalFrame)
		{
			FTestInput Input;
			Input.PrepareFrame(LocalFrame, /*bIsServer*/ false, TickOffset);
			Input.bButton = (LocalFrame % 2) == 0;
			Input.Axis = static_cast<float>(LocalFrame);
			History.RecordData(LocalFrame, &Input);
		}
		return History;
	}

	TEST_CASE("NetworkPhysics - FrameRatio_SetClampsToOneAndScopeRestores", "[Chaos][NetworkPhysics][unit]")
	{
		const int32 RatioBefore = GetNetworkPhysicsFrameRatio();
		CHECK(RatioBefore == 1);

		{
			FScopedFrameRatio ScopedRatio(2);
			CHECK(GetNetworkPhysicsFrameRatio() == 2);

			SetNetworkPhysicsFrameRatio(0);
			CHECK(GetNetworkPhysicsFrameRatio() == 1);

			SetNetworkPhysicsFrameRatio(-3);
			CHECK(GetNetworkPhysicsFrameRatio() == 1);

			SetNetworkPhysicsFrameRatio(4);
			CHECK(GetNetworkPhysicsFrameRatio() == 4);
		}

		CHECK(GetNetworkPhysicsFrameRatio() == RatioBefore);
	}

	TEST_CASE("NetworkPhysics - FrameRatio_RatioOneIsPlainOffset", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(1);

		for (const int32 TickOffset : { -7, 0, 5 })
		{
			for (int32 Frame = -12; Frame <= 12; ++Frame)
			{
				INFO("TickOffset " << TickOffset << " Frame " << Frame);
				CHECK(LocalToServerFrame(Frame, TickOffset) == Frame + TickOffset);
				CHECK(ServerToLocalFrame(Frame, TickOffset) == Frame - TickOffset);
				CHECK(IsServerFrameOnLocalFrame(Frame, TickOffset));
			}
		}
	}

	TEST_CASE("NetworkPhysics - FrameRatio_RatioTwoConversions", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);

		CHECK(LocalToServerFrame(10, 5) == 25);
		CHECK(LocalToServerFrame(0, 5) == 5);
		CHECK(LocalToServerFrame(-3, 4) == -2);
		CHECK(LocalToServerFrame(7, -20) == -6);

		CHECK(ServerToLocalFrame(25, 5) == 10);
		CHECK(ServerToLocalFrame(26, 5) == 10);
		CHECK(ServerToLocalFrame(24, 5) == 9);
		CHECK(ServerToLocalFrame(5, 5) == 0);

		// Server frames before the offset round towards the earlier local frame, not towards zero
		CHECK(ServerToLocalFrame(4, 5) == -1);
		CHECK(ServerToLocalFrame(3, 5) == -1);
		CHECK(ServerToLocalFrame(2, 5) == -2);
		CHECK(ServerToLocalFrame(-6, -20) == 7);
		CHECK(ServerToLocalFrame(-25, 0) == -13);

		CHECK(IsServerFrameOnLocalFrame(25, 5));
		CHECK_FALSE(IsServerFrameOnLocalFrame(26, 5));
		CHECK(IsServerFrameOnLocalFrame(5, 5));
		CHECK_FALSE(IsServerFrameOnLocalFrame(4, 5));
		CHECK(IsServerFrameOnLocalFrame(3, 5));
		CHECK_FALSE(IsServerFrameOnLocalFrame(-25, 0));
		CHECK(IsServerFrameOnLocalFrame(-24, 0));
	}

	TEST_CASE("NetworkPhysics - FrameRatio_RoundTripCoversEachServerFrameOnce", "[Chaos][NetworkPhysics][unit]")
	{
		for (int32 Ratio = 1; Ratio <= 4; ++Ratio)
		{
			FScopedFrameRatio ScopedRatio(Ratio);

			for (const int32 TickOffset : { -7, 0, 3 })
			{
				for (int32 LocalFrame = -10; LocalFrame <= 10; ++LocalFrame)
				{
					INFO("Ratio " << Ratio << " TickOffset " << TickOffset << " LocalFrame " << LocalFrame);

					const int32 FirstServerFrame = LocalToServerFrame(LocalFrame, TickOffset);
					CHECK(LocalToServerFrame(LocalFrame + 1, TickOffset) - FirstServerFrame == Ratio);

					int32 NumOnLocalFrame = 0;
					for (int32 ServerFrame = FirstServerFrame; ServerFrame < FirstServerFrame + Ratio; ++ServerFrame)
					{
						CHECK(ServerToLocalFrame(ServerFrame, TickOffset) == LocalFrame);
						if (IsServerFrameOnLocalFrame(ServerFrame, TickOffset))
						{
							CHECK(ServerFrame == FirstServerFrame);
							++NumOnLocalFrame;
						}
					}
					CHECK(NumOnLocalFrame == 1);
				}
			}
		}
	}

	TEST_CASE("NetworkPhysics - FrameRatio_CopyDataRatioOneSendsOneRecordPerLocalFrame", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(1);
		constexpr int32 TickOffset = 5;

		FInputHistory ClientHistory = MakeClientInputHistory(10, 12, TickOffset);
		FInputHistory SentData(3, /*bIsHistoryLocal*/ false);
		REQUIRE(ClientHistory.CopyData(SentData, 10, 12));

		for (int32 LocalFrame = 10; LocalFrame <= 12; ++LocalFrame)
		{
			INFO("LocalFrame " << LocalFrame);
			const FTestInput* Sent = FindRecord(SentData, LocalFrame);
			REQUIRE(Sent);
			CHECK(Sent->ServerFrame == LocalFrame + TickOffset);
			CHECK(Sent->Axis == static_cast<float>(LocalFrame));
		}

		// The server receives it with no offset and records one input per server frame
		FInputHistory ServerHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		ServerHistory.ReceiveNewData(SentData, /*FrameOffset*/ 0);
		for (int32 LocalFrame = 10; LocalFrame <= 12; ++LocalFrame)
		{
			INFO("LocalFrame " << LocalFrame);
			const FTestInput* Received = FindRecord(ServerHistory, LocalFrame + TickOffset);
			REQUIRE(Received);
			CHECK(Received->ServerFrame == LocalFrame + TickOffset);
			CHECK(Received->Axis == static_cast<float>(LocalFrame));
			CHECK(Received->bReceivedData);
		}
	}

	TEST_CASE("NetworkPhysics - FrameRatio_CopyDataRatioTwoSendsOneCopyPerServerFrame", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);
		constexpr int32 TickOffset = 5;

		FInputHistory ClientHistory = MakeClientInputHistory(10, 12, TickOffset);
		FInputHistory SentData(6, /*bIsHistoryLocal*/ false);
		REQUIRE(ClientHistory.CopyData(SentData, 10, 12));

		for (int32 LocalFrame = 10; LocalFrame <= 12; ++LocalFrame)
		{
			const FTestInput* Source = FindRecord(ClientHistory, LocalFrame);
			REQUIRE(Source);
			CHECK(Source->ServerFrame == LocalFrame * 2 + TickOffset);

			for (int32 Copy = 0; Copy < 2; ++Copy)
			{
				const int32 ServerFrame = LocalFrame * 2 + TickOffset + Copy;
				INFO("LocalFrame " << LocalFrame << " ServerFrame " << ServerFrame);
				const FTestInput* Sent = FindSentCopy(SentData, ServerFrame);
				REQUIRE(Sent);
				CHECK(Sent->ServerFrame == ServerFrame);
				CHECK(Sent->Axis == Source->Axis);
				CHECK(Sent->bButton == Source->bButton);
			}
		}

		// The server steps at its own rate (ratio 1) and gets one input for every server frame the client frames cover
		SetNetworkPhysicsFrameRatio(1);
		FInputHistory ServerHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		ServerHistory.ReceiveNewData(SentData, /*FrameOffset*/ 0);
		for (int32 ServerFrame = 25; ServerFrame <= 30; ++ServerFrame)
		{
			INFO("ServerFrame " << ServerFrame);
			const FTestInput* Received = FindRecord(ServerHistory, ServerFrame);
			REQUIRE(Received);
			CHECK(Received->ServerFrame == ServerFrame);
			CHECK(Received->Axis == static_cast<float>((ServerFrame - TickOffset) / 2));
			CHECK(Received->NumMergedFrames == 0);
		}
	}

	TEST_CASE("NetworkPhysics - FrameRatio_CopyFramesWithOffsetUsesFirstServerFrame", "[Chaos][NetworkPhysics][unit]")
	{
		constexpr int32 TickOffset = 3;

		for (const int32 Ratio : { 1, 2 })
		{
			FScopedFrameRatio ScopedRatio(Ratio);
			FInputHistory ClientHistory = MakeClientInputHistory(10, 12, TickOffset);

			// EndFrame is excluded
			TUniquePtr<Chaos::FBaseRewindHistory> Copy = ClientHistory.CopyFramesWithOffset(10, 13, TickOffset);
			REQUIRE(Copy.IsValid());
			const FInputHistory& CopyHistory = static_cast<const FInputHistory&>(*Copy);
			for (int32 LocalFrame = 10; LocalFrame <= 12; ++LocalFrame)
			{
				INFO("Ratio " << Ratio << " LocalFrame " << LocalFrame);
				const FTestInput* Copied = FindRecord(CopyHistory, LocalFrame);
				REQUIRE(Copied);
				CHECK(Copied->ServerFrame == LocalFrame * Ratio + TickOffset);
			}
		}
	}

	TEST_CASE("NetworkPhysics - FrameRatio_RatioOneReceiveIgnoresFoldFlag", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(1);
		constexpr int32 TickOffset = 4;

		FInputHistory FoldingHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		FoldingHistory.SetFoldOffFrameData(true);
		FInputHistory DefaultHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		FStateHistory StateHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);

		FInputHistory InputBatch = MakeReceivedBatch<FTestInput>(20, 27, TickOffset, &MakeServerInput);
		FInputHistory InputBatchCopy = InputBatch;
		FStateHistory StateBatch = MakeReceivedBatch<FTestState>(20, 27, TickOffset, &MakeServerState);
		FoldingHistory.ReceiveNewData(InputBatch, TickOffset);
		DefaultHistory.ReceiveNewData(InputBatchCopy, TickOffset);
		StateHistory.ReceiveNewData(StateBatch, TickOffset);

		for (int32 ServerFrame = 20; ServerFrame <= 27; ++ServerFrame)
		{
			const int32 LocalFrame = ServerFrame - TickOffset;
			INFO("ServerFrame " << ServerFrame);

			const FTestInput* Folding = FindRecord(FoldingHistory, LocalFrame);
			const FTestInput* Default = FindRecord(DefaultHistory, LocalFrame);
			const FTestState* State = FindRecord(StateHistory, LocalFrame);
			REQUIRE(Folding);
			REQUIRE(Default);
			REQUIRE(State);

			CHECK(Folding->ServerFrame == ServerFrame);
			CHECK(Folding->Axis == static_cast<float>(ServerFrame));
			CHECK(Folding->bButton == ((ServerFrame % 2) != 0));
			CHECK(Folding->NumMergedFrames == 0);
			CHECK(Folding->bReceivedData);

			CHECK(Default->ServerFrame == Folding->ServerFrame);
			CHECK(Default->Axis == Folding->Axis);
			CHECK(Default->bButton == Folding->bButton);
			CHECK(Default->NumMergedFrames == 0);

			CHECK(State->ServerFrame == ServerFrame);
			CHECK(State->Value == ServerFrame * 10);
			CHECK(State->NumMergedFrames == 0);
		}
	}

	TEST_CASE("NetworkPhysics - FrameRatio_RatioTwoInputFoldsServerFramesIntoLocalFrame", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);
		constexpr int32 TickOffset = 4;

		FInputHistory ClientHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		ClientHistory.SetFoldOffFrameData(true);

		// Server frames 20..27 are local frames 8..11, two server frames each
		FInputHistory Batch = MakeReceivedBatch<FTestInput>(20, 27, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(Batch, TickOffset);

		for (int32 LocalFrame = 8; LocalFrame <= 11; ++LocalFrame)
		{
			const int32 FirstServerFrame = LocalFrame * 2 + TickOffset;
			INFO("LocalFrame " << LocalFrame);

			const FTestInput* Record = FindRecord(ClientHistory, LocalFrame);
			REQUIRE(Record);
			CHECK(Record->bReceivedData);
			CHECK(Record->NumMergedFrames == 1);
			CHECK(Record->bButton);
			CHECK(Record->Axis == static_cast<float>(FirstServerFrame) + 0.5f);
			// The record keeps the newest server frame folded into it
			CHECK(Record->ServerFrame == FirstServerFrame + 1);
		}

		CHECK(FindRecord(ClientHistory, 7) == nullptr);
		CHECK(FindRecord(ClientHistory, 12) == nullptr);
	}

	TEST_CASE("NetworkPhysics - FrameRatio_RatioTwoStateKeepsFirstServerFrame", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);
		FScopedStartResimInsideFrame ScopedStartInsideFrame(false);
		constexpr int32 TickOffset = 4;

		FStateHistory ClientHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);

		// Starts and ends between two local frames: 21 belongs to local frame 8 and 28 starts local frame 12
		FStateHistory Batch = MakeReceivedBatch<FTestState>(21, 29, TickOffset, &MakeServerState);
		ClientHistory.ReceiveNewData(Batch, TickOffset);

		CHECK(FindRecord(ClientHistory, 8) == nullptr);
		for (int32 LocalFrame = 9; LocalFrame <= 12; ++LocalFrame)
		{
			const int32 FirstServerFrame = LocalFrame * 2 + TickOffset;
			INFO("LocalFrame " << LocalFrame);

			const FTestState* Record = FindRecord(ClientHistory, LocalFrame);
			REQUIRE(Record);
			CHECK(Record->ServerFrame == FirstServerFrame);
			CHECK(Record->Value == FirstServerFrame * 10);
			CHECK(Record->NumMergedFrames == 0);
			CHECK(Record->bReceivedData);
		}
	}

	/** With np2.Resim.StartResimInsideFrame, a received state asks when a resimulation from its local frame starts: inside the frame for a
	  * server frame inside it, at the frame start for a server frame that starts it. The history hands out the requests of its last receive. */
	TEST_CASE("NetworkPhysics - FrameRatio_RatioTwoStateGivesResimStartRequests", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);
		FScopedStartResimInsideFrame ScopedStartInsideFrame(true);
		constexpr int32 TickOffset = 4;

		FStateHistory ClientHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		TArray<FIntVector> Requests;
		const auto CollectRequest = [&Requests](const int32 LocalFrame, const int32 Step, const int32 NumSteps)
		{
			Requests.Add(FIntVector(LocalFrame, Step, NumSteps));
		};

		// Server frame 21 is the second server step of local frame 8, which starts at server frame 20
		FStateHistory InsideBatch = MakeReceivedBatch<FTestState>(21, 21, TickOffset, &MakeServerState);
		ClientHistory.ReceiveNewData(InsideBatch, TickOffset);
		ClientHistory.ConsumeResimStartRequests_Internal(CollectRequest);
		REQUIRE(Requests.Num() == 1);
		CHECK(Requests[0].X == 8);
		CHECK(Requests[0].Y == 1);
		CHECK(Requests[0].Z == 2);

		Requests.Reset();
		ClientHistory.ConsumeResimStartRequests_Internal(CollectRequest);
		CHECK(Requests.IsEmpty());

		// Server frames 22 and 24 start local frames 9 and 10; the request of the first receive is not handed out after the second receive
		FStateHistory FirstStartBatch = MakeReceivedBatch<FTestState>(22, 22, TickOffset, &MakeServerState);
		ClientHistory.ReceiveNewData(FirstStartBatch, TickOffset);
		FStateHistory SecondStartBatch = MakeReceivedBatch<FTestState>(24, 24, TickOffset, &MakeServerState);
		ClientHistory.ReceiveNewData(SecondStartBatch, TickOffset);
		ClientHistory.ConsumeResimStartRequests_Internal(CollectRequest);
		REQUIRE(Requests.Num() == 1);
		CHECK(Requests[0].X == 10);
		CHECK(Requests[0].Y == INDEX_NONE);
	}

	TEST_CASE("NetworkPhysics - FrameRatio_RatioTwoInputResendInLaterBatch", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);
		constexpr int32 TickOffset = 4;

		FInputHistory ClientHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		ClientHistory.SetFoldOffFrameData(true);

		// The first batch ends with server frame 23, the second server frame of local frame 9
		FInputHistory FirstBatch = MakeReceivedBatch<FTestInput>(20, 23, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(FirstBatch, TickOffset);

		const FTestInput* FirstRecord = FindRecord(ClientHistory, 9);
		REQUIRE(FirstRecord);
		const FTestInput RecordBeforeResend = *FirstRecord;
		CHECK(RecordBeforeResend.ServerFrame == 23);
		CHECK(RecordBeforeResend.NumMergedFrames == 1);

		// Local frame 9 complete in both batches: the resend leaves it as it is. Local frame 10 is new.
		FInputHistory SecondBatch = MakeReceivedBatch<FTestInput>(22, 25, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(SecondBatch, TickOffset);

		const FTestInput* ResentRecord = FindRecord(ClientHistory, 9);
		REQUIRE(ResentRecord);
		CHECK(ResentRecord->ServerFrame == RecordBeforeResend.ServerFrame);
		CHECK(ResentRecord->NumMergedFrames == RecordBeforeResend.NumMergedFrames);
		CHECK(ResentRecord->Axis == RecordBeforeResend.Axis);

		const FTestInput* NewRecord = FindRecord(ClientHistory, 10);
		REQUIRE(NewRecord);
		CHECK(NewRecord->ServerFrame == 25);
		CHECK(NewRecord->NumMergedFrames == 1);
		CHECK(NewRecord->Axis == 24.5f);
	}

	TEST_CASE("NetworkPhysics - FrameRatio_RatioTwoInputCompletedByLaterBatch", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);
		constexpr int32 TickOffset = 4;

		FInputHistory ClientHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		ClientHistory.SetFoldOffFrameData(true);

		// The first batch ends with server frame 24, the first server frame of local frame 10 (button released)
		FInputHistory FirstBatch = MakeReceivedBatch<FTestInput>(20, 24, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(FirstBatch, TickOffset);

		const FTestInput* PartialRecord = FindRecord(ClientHistory, 10);
		REQUIRE(PartialRecord);
		CHECK(PartialRecord->ServerFrame == 24);
		CHECK_FALSE(PartialRecord->bButton);
		CHECK(PartialRecord->NumMergedFrames == 0);

		// The second batch brings server frame 25 (button pressed) for local frame 10, a redundant 23 and a new local frame 11
		FInputHistory SecondBatch = MakeReceivedBatch<FTestInput>(23, 27, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(SecondBatch, TickOffset);

		const FTestInput* CompletedRecord = FindRecord(ClientHistory, 10);
		REQUIRE(CompletedRecord);
		CHECK(CompletedRecord->ServerFrame == 25);
		CHECK(CompletedRecord->bButton);
		CHECK(CompletedRecord->bReceivedData);
		INFO("Axis of local frame 10 after the second batch " << CompletedRecord->Axis << ", merged frames " << CompletedRecord->NumMergedFrames);
		CHECK(CompletedRecord->Axis == 24.5f);
		CHECK(CompletedRecord->NumMergedFrames == 1);

		const FTestInput* Frame9 = FindRecord(ClientHistory, 9);
		REQUIRE(Frame9);
		CHECK(Frame9->ServerFrame == 23);
		CHECK(Frame9->NumMergedFrames == 1);

		const FTestInput* Frame11 = FindRecord(ClientHistory, 11);
		REQUIRE(Frame11);
		CHECK(Frame11->ServerFrame == 27);
		CHECK(Frame11->Axis == 26.5f);
	}

	TEST_CASE("NetworkPhysics - FrameRatio_FoldFlagFollowsHistoryCopiesAndHelperRole", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);
		constexpr int32 TickOffset = 4;

		FInputHistory FoldingHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		FoldingHistory.SetFoldOffFrameData(true);

		const TNetworkPhysicsDataHelper<FTestInput> InputHelper(ENetworkPhysicsDataRole::Input);
		const TNetworkPhysicsDataHelper<FTestInput> DefaultHelper;

		TUniquePtr<Chaos::FBaseRewindHistory> NewHistory = FoldingHistory.CreateNew();
		NewHistory->ResizeDataHistory(ReceiverHistorySize);
		TUniquePtr<Chaos::FBaseRewindHistory> ClonedHistory = FoldingHistory.Clone();
		TUniquePtr<Chaos::FBaseRewindHistory> InputHelperHistory = InputHelper.CreateUniqueRewindHistory(ReceiverHistorySize);
		TUniquePtr<Chaos::FBaseRewindHistory> DefaultHelperHistory = DefaultHelper.CreateUniqueRewindHistory(ReceiverHistorySize);

		struct FCase
		{
			const char* Name;
			Chaos::FBaseRewindHistory* History;
			bool bExpectFold;
		};
		const FCase Cases[] = {
			{ "CreateNew", NewHistory.Get(), true },
			{ "Clone", ClonedHistory.Get(), true },
			{ "InputHelper", InputHelperHistory.Get(), true },
			{ "DefaultHelper", DefaultHelperHistory.Get(), false },
		};

		for (const FCase& Case : Cases)
		{
			INFO(Case.Name);
			REQUIRE(Case.History);

			FInputHistory Batch = MakeReceivedBatch<FTestInput>(20, 21, TickOffset, &MakeServerInput);
			Case.History->ReceiveNewData(Batch, TickOffset, /*CompareDataForRewind*/ false, /*bImportant*/ false, /*TryInjectAtFrame*/ INDEX_NONE);

			const FTestInput* Record = FindRecord(static_cast<const FInputHistory&>(*Case.History), 8);
			REQUIRE(Record);
			if (Case.bExpectFold)
			{
				CHECK(Record->ServerFrame == 21);
				CHECK(Record->NumMergedFrames == 1);
			}
			else
			{
				// Without folding the history keeps the server frame that starts the local frame, as for a state
				CHECK(Record->ServerFrame == 20);
				CHECK(Record->NumMergedFrames == 0);
			}
		}
	}

	TEST_CASE("NetworkPhysics - FrameRatio_RatioTwoInputMissingEarlierServerFrameFoldedLater", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);
		constexpr int32 TickOffset = 4;

		FInputHistory ClientHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		ClientHistory.SetFoldOffFrameData(true);

		// Server frame 24 (the first of local frame 10) is lost, 25 arrives first
		FInputHistory FirstBatch = MakeReceivedBatch<FTestInput>(25, 25, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(FirstBatch, TickOffset);

		// The missing server frame arrives later, older than the record: it is folded in, and folded once
		FInputHistory SecondBatch = MakeReceivedBatch<FTestInput>(24, 24, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(SecondBatch, TickOffset);
		FInputHistory ThirdBatch = MakeReceivedBatch<FTestInput>(24, 25, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(ThirdBatch, TickOffset);

		const FTestInput* Record = FindRecord(ClientHistory, 10);
		REQUIRE(Record);
		CHECK(Record->ServerFrame == 25);
		CHECK(Record->bButton);
		CHECK(Record->NumMergedFrames == 1);
		CHECK(Record->Axis == 24.5f);
	}

	TEST_CASE("NetworkPhysics - FrameRatio_RatioTwoPartialInputKeepsPredictedInput", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);
		constexpr int32 TickOffset = 4;

		// Locally predicted inputs for local frames 8..11: the button is pressed on even local frames, the axis is the local frame number
		FInputHistory ClientHistory = MakeClientInputHistory(8, 11, TickOffset);
		ClientHistory.SetFoldOffFrameData(true);

		// The server sends only server frame 24 of local frame 10, as it does for an altered input
		FInputHistory Batch = MakeReceivedBatch<FTestInput>(24, 24, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(Batch, TickOffset);

		const FTestInput* Record = FindRecord(ClientHistory, 10);
		REQUIRE(Record);
		CHECK(Record->bReceivedData);
		CHECK(Record->ServerFrame == 24);
		// Predicted input (button pressed, axis 10) merged with the server's (button released, axis 24)
		CHECK(Record->bButton);
		CHECK(Record->Axis == 17.0f);
		CHECK(Record->NumMergedFrames == 1);
	}

	TEST_CASE("NetworkPhysics - FrameRatio_ServerDeltaTimeIsStored", "[Chaos][NetworkPhysics][unit]")
	{
		using UE::NetworkPhysicsUtils::GetNetworkPhysicsServerDeltaTime;
		using UE::NetworkPhysicsUtils::SetNetworkPhysicsServerDeltaTime;

		const float Saved = GetNetworkPhysicsServerDeltaTime();
		SetNetworkPhysicsServerDeltaTime(1.0f / 120.0f);
		CHECK(GetNetworkPhysicsServerDeltaTime() == 1.0f / 120.0f);
		SetNetworkPhysicsServerDeltaTime(-1.0f);
		CHECK(GetNetworkPhysicsServerDeltaTime() == 0.0f);
		SetNetworkPhysicsServerDeltaTime(Saved);
	}

	TEST_CASE("NetworkPhysics - FrameRatio_RatioTwoResendOfNewestNotMergedTwice", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);
		constexpr int32 TickOffset = 4;

		FInputHistory ClientHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		ClientHistory.SetFoldOffFrameData(true);

		// Server frame 25 arrives first, then a batch with the missing 24 and a resend of 25
		FInputHistory FirstBatch = MakeReceivedBatch<FTestInput>(25, 25, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(FirstBatch, TickOffset);
		FInputHistory SecondBatch = MakeReceivedBatch<FTestInput>(24, 25, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(SecondBatch, TickOffset);

		const FTestInput* Record = FindRecord(ClientHistory, 10);
		REQUIRE(Record);
		CHECK(Record->ServerFrame == 25);
		CHECK(Record->NumMergedFrames == 1);
		CHECK(Record->Axis == 24.5f);
	}

	TEST_CASE("NetworkPhysics - FrameRatio_RatioTwoLateServerFrameReplacesPrediction", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);
		constexpr int32 TickOffset = 4;

		FInputHistory ClientHistory = MakeClientInputHistory(8, 11, TickOffset);
		ClientHistory.SetFoldOffFrameData(true);

		// Server frame 24 alone: local frame 10 keeps its predicted input for server frame 25
		FInputHistory FirstBatch = MakeReceivedBatch<FTestInput>(24, 24, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(FirstBatch, TickOffset);
		const FTestInput* PartialRecord = FindRecord(ClientHistory, 10);
		REQUIRE(PartialRecord);
		CHECK(PartialRecord->Axis == 17.0f);

		// Server frame 25 arrives: the record is the two server frames only, the prediction is gone
		FInputHistory SecondBatch = MakeReceivedBatch<FTestInput>(25, 25, TickOffset, &MakeServerInput);
		ClientHistory.ReceiveNewData(SecondBatch, TickOffset);
		const FTestInput* Record = FindRecord(ClientHistory, 10);
		REQUIRE(Record);
		CHECK(Record->bReceivedData);
		CHECK(Record->ServerFrame == 25);
		CHECK(Record->bButton);
		CHECK(Record->Axis == 24.5f);
		CHECK(Record->NumMergedFrames == 1);
	}

	/** Important inputs are sparse: their copies fill a history sized by their number, and the receiver gets all of them */
	TEST_CASE("NetworkPhysics - FrameRatio_RatioTwoSparseImportantInputsAllSent", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);
		constexpr int32 TickOffset = 0;

		FInputHistory ClientHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ true);
		for (const int32 LocalFrame : { 10, 20 })
		{
			FTestInput Input;
			Input.PrepareFrame(LocalFrame, /*bIsServer*/ false, TickOffset);
			Input.Axis = static_cast<float>(LocalFrame);
			Input.bImportant = true;
			ClientHistory.RecordData(LocalFrame, &Input);
		}

		const int32 Count = ClientHistory.CountValidData(10, 20, /*bIncludeUnimportant*/ false, /*bIncludeImportant*/ true);
		REQUIRE(Count == 2);
		FInputHistory SentData(Count * 2, /*bIsHistoryLocal*/ false);
		REQUIRE(ClientHistory.CopyData(SentData, 10, 20, /*bIncludeUnimportant*/ false, /*bIncludeImportant*/ true));

		SetNetworkPhysicsFrameRatio(1);
		FInputHistory ServerHistory(ReceiverHistorySize * 2, /*bIsHistoryLocal*/ false);
		ServerHistory.ReceiveNewData(SentData, /*FrameOffset*/ 0, /*CompareDataForRewind*/ false, /*bImportant*/ true);
		for (const int32 ServerFrame : { 20, 21, 40, 41 })
		{
			INFO("ServerFrame " << ServerFrame);
			const FTestInput* Received = FindRecord(ServerHistory, ServerFrame);
			REQUIRE(Received);
			CHECK(Received->Axis == static_cast<float>(ServerFrame / 2));
		}
	}

	/** MergeData is not associative (the axis is averaged), so the server frames of a local frame must merge in their own order, whatever the
	  * order of arrival */
	TEST_CASE("NetworkPhysics - FrameRatio_RatioThreeFoldDoesNotDependOnArrivalOrder", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(3);
		constexpr int32 TickOffset = 3;

		// Local frame 10 covers server frames 33, 34 and 35
		FInputHistory InOrderHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		InOrderHistory.SetFoldOffFrameData(true);
		FInputHistory InOrderBatch = MakeReceivedBatch<FTestInput>(33, 35, TickOffset, &MakeServerInput);
		InOrderHistory.ReceiveNewData(InOrderBatch, TickOffset);

		FInputHistory OutOfOrderHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		OutOfOrderHistory.SetFoldOffFrameData(true);
		for (const int32 ServerFrame : { 34, 33, 35 })
		{
			FInputHistory Batch = MakeReceivedBatch<FTestInput>(ServerFrame, ServerFrame, TickOffset, &MakeServerInput);
			OutOfOrderHistory.ReceiveNewData(Batch, TickOffset);
		}

		const FTestInput* InOrderRecord = FindRecord(InOrderHistory, 10);
		const FTestInput* OutOfOrderRecord = FindRecord(OutOfOrderHistory, 10);
		REQUIRE(InOrderRecord);
		REQUIRE(OutOfOrderRecord);
		CHECK(InOrderRecord->Axis == 34.25f);
		CHECK(OutOfOrderRecord->Axis == InOrderRecord->Axis);
		CHECK(OutOfOrderRecord->bButton == InOrderRecord->bButton);
		CHECK(OutOfOrderRecord->ServerFrame == 35);
		CHECK(OutOfOrderRecord->NumMergedFrames == 2);
	}

	/** After a tick offset correction, another server frame takes the place of a received one among the server frames of a local frame: it is new
	  * data, not a resend */
	TEST_CASE("NetworkPhysics - FrameRatio_RatioTwoTickOffsetChangeKeepsNewServerFrame", "[Chaos][NetworkPhysics][unit]")
	{
		FScopedFrameRatio ScopedRatio(2);

		FInputHistory ClientHistory(ReceiverHistorySize, /*bIsHistoryLocal*/ false);
		ClientHistory.SetFoldOffFrameData(true);

		// With offset 4, server frame 24 is the first server frame of local frame 10
		FInputHistory FirstBatch = MakeReceivedBatch<FTestInput>(24, 24, /*TickOffset*/ 4, &MakeServerInput);
		ClientHistory.ReceiveNewData(FirstBatch, /*FrameOffset*/ 4);

		// With offset 5, server frame 25 is the first server frame of local frame 10
		FInputHistory SecondBatch = MakeReceivedBatch<FTestInput>(25, 25, /*TickOffset*/ 5, &MakeServerInput);
		ClientHistory.ReceiveNewData(SecondBatch, /*FrameOffset*/ 5);

		const FTestInput* Record = FindRecord(ClientHistory, 10);
		REQUIRE(Record);
		CHECK(Record->ServerFrame == 25);
		CHECK(Record->bButton);
		CHECK(Record->NumMergedFrames == 1);
		CHECK(Record->Axis == 24.5f);
	}
}
}

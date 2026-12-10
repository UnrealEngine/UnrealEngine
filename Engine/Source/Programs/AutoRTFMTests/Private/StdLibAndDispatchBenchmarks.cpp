// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Benchmarks for transactional code shapes that the Verse native benchmarks
// (Engine/Source/Programs/VerseBenchmarkNative) do not cover: standard library
// containers and algorithms, pointer-heavy intrusive structures and virtual
// dispatch, plus a single-barrier control. Each runs as a batch of modest
// transactions.

#include "AutoRTFM.h"
#include "Catch2Includes.h"
#include "Math/Vector.h"

#include <algorithm>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

namespace
{

constexpr int NumTransactions = 64;

// Kept out of line so each call is a function with exactly one write barrier.
[[clang::noinline]] void SetSingle(int32* Out, int32 Value)
{
	*Out = Value;
}

struct FListNode
{
	FListNode* Prev = nullptr;
	FListNode* Next = nullptr;
	int32 Value = 0;
	int32 Generation = 0;
};

struct FList
{
	FListNode Head;

	FList()
	{
		Head.Prev = &Head;
		Head.Next = &Head;
	}

	[[clang::noinline]] static void Unlink(FListNode* Node)
	{
		Node->Prev->Next = Node->Next;
		Node->Next->Prev = Node->Prev;
		Node->Prev = nullptr;
		Node->Next = nullptr;
	}

	[[clang::noinline]] void PushBack(FListNode* Node)
	{
		Node->Prev = Head.Prev;
		Node->Next = &Head;
		Head.Prev->Next = Node;
		Head.Prev = Node;
		Node->Generation++;
	}
};

class FActorBase
{
public:
	virtual ~FActorBase() = default;
	virtual void Tick(float DeltaTime) = 0;

	FVector3f Location = FVector3f::ZeroVector;
	float Age = 0;
	int32 TickCount = 0;
};

class FMovingActor : public FActorBase
{
public:
	void Tick(float DeltaTime) override
	{
		Location += Velocity * DeltaTime;
		Age += DeltaTime;
		TickCount++;
	}

	FVector3f Velocity{1, 2, 3};
};

class FBlinkingActor : public FActorBase
{
public:
	void Tick(float DeltaTime) override
	{
		Age += DeltaTime;
		bVisible = !bVisible;
		TickCount++;
	}

	bool bVisible = false;
};

} // anonymous namespace

TEST_CASE("Benchmarks.StdLibAndDispatch")
{
	BENCHMARK_ADVANCED("std::unordered_map: increment 128 keys")(Catch::Benchmark::Chronometer Meter)
	{
		std::unordered_map<int, int> Map;
		for (int I = 0; I < 1024; I++)
		{
			Map[I] = I;
		}
		Meter.measure([&]
		{
			for (int T = 0; T < NumTransactions; T++)
			{
				AutoRTFM::Transact([&]
				{
					for (int I = 0; I < 128; I++)
					{
						Map[(I * 37 + T) & 1023] += 1;
					}
				});
			}
			return Map.size();
		});
	};

	BENCHMARK_ADVANCED("std::map: insert then erase 64 keys")(Catch::Benchmark::Chronometer Meter)
	{
		std::map<int, int> Map;
		for (int I = 0; I < 512; I++)
		{
			Map[I * 2] = I;
		}
		Meter.measure([&]
		{
			for (int T = 0; T < NumTransactions; T++)
			{
				AutoRTFM::Transact([&]
				{
					for (int I = 0; I < 64; I++)
					{
						Map.emplace(((I * 97 + T) % 512) * 2 + 1, I);
					}
					for (int I = 0; I < 64; I++)
					{
						Map.erase(((I * 97 + T) % 512) * 2 + 1);
					}
				});
			}
			return Map.size();
		});
	};

	BENCHMARK_ADVANCED("std::sort: 512 ints")(Catch::Benchmark::Chronometer Meter)
	{
		std::vector<int> Values(512);
		Meter.measure([&]
		{
			for (int T = 0; T < NumTransactions / 4; T++)
			{
				for (int I = 0; I < static_cast<int>(Values.size()); I++)
				{
					Values[I] = (I * 7919 + T) % 1031;
				}
				AutoRTFM::Transact([&]
				{
					// libc++ ships uninstrumented explicit instantiations of std::sort for builtin
					// types with the default comparator, which cannot be called in the closed. A
					// custom comparator forces an instrumented instantiation in this file.
					std::sort(Values.begin(), Values.end(), [](int A, int B) { return A < B; });
				});
			}
			return Values[100];
		});
	};

	BENCHMARK_ADVANCED("Intrusive list: rotate 128 nodes")(Catch::Benchmark::Chronometer Meter)
	{
		std::vector<FListNode> Nodes(1024);
		FList List;
		for (FListNode& Node : Nodes)
		{
			List.PushBack(&Node);
		}
		Meter.measure([&]
		{
			for (int T = 0; T < NumTransactions; T++)
			{
				AutoRTFM::Transact([&]
				{
					for (int I = 0; I < 128; I++)
					{
						FListNode* const Node = List.Head.Next;
						FList::Unlink(Node);
						List.PushBack(Node);
					}
				});
			}
			return List.Head.Next->Generation;
		});
	};

	BENCHMARK_ADVANCED("Virtual dispatch: tick 512 actors of 2 types")(Catch::Benchmark::Chronometer Meter)
	{
		std::vector<std::unique_ptr<FActorBase>> Actors;
		for (int I = 0; I < 512; I++)
		{
			if (I % 3 == 0)
			{
				Actors.push_back(std::make_unique<FBlinkingActor>());
			}
			else
			{
				Actors.push_back(std::make_unique<FMovingActor>());
			}
		}
		Meter.measure([&]
		{
			for (int T = 0; T < NumTransactions / 4; T++)
			{
				AutoRTFM::Transact([&]
				{
					for (std::unique_ptr<FActorBase>& Actor : Actors)
					{
						Actor->Tick(1.0f / 30.0f);
					}
				});
			}
			return Actors[5]->TickCount;
		});
	};

	BENCHMARK_ADVANCED("Control: single-barrier setter, 1024 calls")(Catch::Benchmark::Chronometer Meter)
	{
		std::vector<int32> Values(1024);
		Meter.measure([&]
		{
			for (int T = 0; T < NumTransactions / 4; T++)
			{
				AutoRTFM::Transact([&]
				{
					for (int32 I = 0; I < static_cast<int32>(Values.size()); I++)
					{
						SetSingle(&Values[I], I + T);
					}
				});
			}
			return Values[9];
		});
	};
}

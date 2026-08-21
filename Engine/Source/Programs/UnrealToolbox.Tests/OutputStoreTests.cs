// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers <see cref="OutputStore"/>, the store a journey's output is: one producer publishing lines and any number of
	/// subscribers, each handed the whole output so far the moment it subscribes and again on every line after — one step
	/// under one lock, so a subscriber joining mid-storm gets every line exactly once with nothing lost between the
	/// catch-up and the tail.
	/// </summary>
	public class OutputStoreTests
	{
		static OutputLine Line(string text) => new OutputLine(text, OutputSource.StdOut);

		static OutputStore Empty() => new OutputStore(Array.Empty<OutputLine>());

		// Accumulates what each snapshot brings that the caller has not already taken — how every real subscriber reads.
		static IDisposable Accumulate(OutputStore store, List<OutputLine> into)
			=> store.Subscribe(snapshot =>
			{
				lock (into)
				{
					for (int idx = into.Count; idx < snapshot.Count; idx++)
					{
						into.Add(snapshot[idx]);
					}
				}
			});

		[Fact]
		public void A_subscriber_is_handed_the_current_snapshot_synchronously_as_it_subscribes()
		{
			OutputStore store = Empty();
			store.Publish(Line("first"));
			store.Publish(Line("second"));

			List<IReadOnlyList<OutputLine>> snapshots = new List<IReadOnlyList<OutputLine>>();
			using IDisposable subscription = store.Subscribe(snapshots.Add);

			// Subscribing is itself a delivery — the whole output so far, not only what comes after.
			IReadOnlyList<OutputLine> seed = Assert.Single(snapshots);
			Assert.Equal(new[] { "first", "second" }, seed.Select(line => line.Text));
		}

		[Fact]
		public void A_subscriber_joining_after_some_lines_is_caught_up_and_then_tails()
		{
			OutputStore store = Empty();
			store.Publish(Line("before"));

			List<OutputLine> observed = new List<OutputLine>();
			using IDisposable subscription = Accumulate(store, observed);
			Assert.Equal(new[] { "before" }, observed.Select(line => line.Text));

			store.Publish(Line("after"));

			Assert.Equal(new[] { "before", "after" }, observed.Select(line => line.Text));
		}

		[Fact]
		public void Every_subscriber_is_handed_the_whole_snapshot_on_every_line()
		{
			OutputStore store = Empty();
			List<IReadOnlyList<OutputLine>> first = new List<IReadOnlyList<OutputLine>>();
			List<IReadOnlyList<OutputLine>> second = new List<IReadOnlyList<OutputLine>>();

			using IDisposable firstSubscription = store.Subscribe(first.Add);
			store.Publish(Line("a"));
			using IDisposable secondSubscription = store.Subscribe(second.Add);
			store.Publish(Line("b"));

			// One subscriber's reading never rations another's: each snapshot is the whole output, whenever the subscriber
			// joined.
			Assert.Equal(new[] { 0, 1, 2 }, first.Select(snapshot => snapshot.Count));
			Assert.Equal(new[] { 1, 2 }, second.Select(snapshot => snapshot.Count));
			Assert.Equal(new[] { "a", "b" }, first[^1].Select(line => line.Text));
			Assert.Equal(new[] { "a", "b" }, second[^1].Select(line => line.Text));
		}

		[Fact]
		public void A_snapshot_a_subscriber_holds_does_not_change_under_it()
		{
			OutputStore store = Empty();
			store.Publish(Line("first"));

			IReadOnlyList<OutputLine>? taken = null;
			using IDisposable subscription = store.Subscribe(snapshot => taken ??= snapshot);

			store.Publish(Line("second"));

			// A snapshot is a value, not a window onto the store: what a subscriber was handed stays what it was handed.
			Assert.Equal(new[] { "first" }, taken!.Select(line => line.Text));
			Assert.Equal(new[] { "first", "second" }, store.Snapshot.Select(line => line.Text));
		}

		[Fact]
		public void A_store_starts_from_the_output_it_was_seeded_with()
		{
			OutputStore store = new OutputStore(new[] { Line("from an earlier run") });

			List<OutputLine> observed = new List<OutputLine>();
			using IDisposable subscription = Accumulate(store, observed);

			Assert.Equal(new[] { "from an earlier run" }, observed.Select(line => line.Text));
			Assert.Equal(new[] { "from an earlier run" }, store.Snapshot.Select(line => line.Text));
		}

		[Fact]
		public void A_released_subscriber_stops_receiving_and_the_rest_carry_on()
		{
			OutputStore store = Empty();
			List<OutputLine> released = new List<OutputLine>();
			List<OutputLine> kept = new List<OutputLine>();
			IDisposable releasedSubscription = Accumulate(store, released);
			using IDisposable keptSubscription = Accumulate(store, kept);

			store.Publish(Line("shared"));
			releasedSubscription.Dispose();
			store.Publish(Line("after the release"));

			Assert.Equal(new[] { "shared" }, released.Select(line => line.Text));
			Assert.Equal(new[] { "shared", "after the release" }, kept.Select(line => line.Text));

			// Releasing twice is a no-op, not a release of the other subscription over the same method.
			releasedSubscription.Dispose();
			store.Publish(Line("later still"));
			Assert.Equal(new[] { "shared", "after the release", "later still" }, kept.Select(line => line.Text));
		}

		[Fact]
		public void Two_subscriptions_over_the_same_callback_are_released_one_at_a_time()
		{
			OutputStore store = Empty();
			int deliveries = 0;
			void OnSnapshot(IReadOnlyList<OutputLine> snapshot) => deliveries++;

			IDisposable first = store.Subscribe(OnSnapshot);
			using IDisposable second = store.Subscribe(OnSnapshot);
			deliveries = 0;

			store.Publish(Line("a"));
			Assert.Equal(2, deliveries);

			first.Dispose();
			store.Publish(Line("b"));
			Assert.Equal(3, deliveries);
		}

		[Fact]
		public void WhenIdle_runs_its_handler_at_once_on_a_store_nothing_is_reading()
		{
			OutputStore store = Empty();
			store.Publish(Line("from a run nobody watched"));

			// No reader to wait for, so there is nothing to wait for: the handler runs synchronously, inside the call.
			int idle = 0;
			store.WhenIdle(() => idle++);

			Assert.Equal(1, idle);
		}

		[Fact]
		public void WhenIdle_waits_for_the_last_subscriber_to_release()
		{
			OutputStore store = Empty();
			IDisposable first = store.Subscribe(_ => { });
			IDisposable second = store.Subscribe(_ => { });

			int idle = 0;
			store.WhenIdle(() => idle++);
			Assert.Equal(0, idle);

			store.Publish(Line("a"));
			Assert.Equal(0, idle);

			// Losing one of two readers is not losing the last one.
			first.Dispose();
			Assert.Equal(0, idle);

			second.Dispose();
			Assert.Equal(1, idle);
		}

		[Fact]
		public void WhenIdle_runs_its_handler_exactly_once()
		{
			OutputStore store = Empty();
			IDisposable subscription = store.Subscribe(_ => { });

			int idle = 0;
			store.WhenIdle(() => idle++);

			subscription.Dispose();
			Assert.Equal(1, idle);

			// Releasing the same subscription again is not a second loss of the last reader, and a store read and released
			// again does not re-run a handler that has already had its answer.
			subscription.Dispose();
			Assert.Equal(1, idle);

			store.Subscribe(_ => { }).Dispose();
			Assert.Equal(1, idle);
		}

		[Fact]
		public void Every_handler_waiting_on_the_store_runs_when_it_goes_idle()
		{
			OutputStore store = Empty();
			IDisposable subscription = store.Subscribe(_ => { });

			List<string> ran = new List<string>();
			store.WhenIdle(() => ran.Add("first"));
			store.WhenIdle(() => ran.Add("second"));
			Assert.Empty(ran);

			subscription.Dispose();

			Assert.Equal(new[] { "first", "second" }, ran);
		}

		[Fact]
		public void A_handler_registered_after_the_store_went_idle_runs_at_once()
		{
			OutputStore store = Empty();
			IDisposable subscription = store.Subscribe(_ => { });

			int first = 0;
			store.WhenIdle(() => first++);
			subscription.Dispose();
			Assert.Equal(1, first);

			// The store is idle again from the next caller's point of view — there is no "already fired" state for it to
			// fall into and never hear back from.
			int second = 0;
			store.WhenIdle(() => second++);
			Assert.Equal(1, second);
		}

		[Fact]
		public void A_deferred_idle_handler_runs_outside_the_stores_lock()
		{
			OutputStore store = Empty();
			IDisposable subscription = store.Subscribe(_ => { });

			// The handler is the owner releasing whatever holds the store, so it does unbounded work while another thread
			// is still free to use the store. Run under the lock, the publish below could not complete and this waits out
			// its timeout.
			bool handlerRan = false;
			bool otherThreadGotThrough = false;
			store.WhenIdle(() =>
			{
				handlerRan = true;
				Task concurrent = Task.Run(() => store.Publish(Line("from another thread")));
				otherThreadGotThrough = concurrent.Wait(TimeSpan.FromSeconds(10));
			});

			subscription.Dispose();

			Assert.True(handlerRan);
			Assert.True(otherThreadGotThrough, "The idle handler held the store's lock, blocking another thread's publish.");
			Assert.Equal(new[] { "from another thread" }, store.Snapshot.Select(line => line.Text));
		}

		[Fact]
		public void An_immediate_idle_handler_runs_outside_the_stores_lock()
		{
			OutputStore store = Empty();

			// The same guarantee on the path that never waits: an owner releasing a store nothing ever read is not holding
			// its lock while it does so.
			bool handlerRan = false;
			bool otherThreadGotThrough = false;
			store.WhenIdle(() =>
			{
				handlerRan = true;
				Task concurrent = Task.Run(() => store.Publish(Line("from another thread")));
				otherThreadGotThrough = concurrent.Wait(TimeSpan.FromSeconds(10));
			});

			Assert.True(handlerRan);
			Assert.True(otherThreadGotThrough, "The idle handler held the store's lock, blocking another thread's publish.");
			Assert.Equal(new[] { "from another thread" }, store.Snapshot.Select(line => line.Text));
		}

		[Fact]
		public async Task A_subscriber_joining_mid_storm_gets_every_line_exactly_once_and_in_order()
		{
			OutputStore store = Empty();
			const int LineCount = 2000;

			TaskCompletionSource publishing = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource subscribed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task producer = Task.Run(async () =>
			{
				try
				{
					for (int idx = 0; idx < LineCount; idx++)
					{
						store.Publish(Line($"line {idx}"));
						if (idx == 0)
						{
							publishing.TrySetResult();
							await subscribed.Task;
						}
					}
				}
				catch (Exception ex)
				{
					publishing.TrySetException(ex);
					throw;
				}
			});

			List<OutputLine> observed = new List<OutputLine>();
			IDisposable? subscription = null;
			try
			{
				await publishing.Task.WaitAsync(TimeSpan.FromSeconds(30));

				// Subscribing lands in the middle of the storm: the catch-up and the registration are one step, so there is no
				// window for a line to fall between them or be delivered on both sides of them.
				subscription = Accumulate(store, observed);
				subscribed.TrySetResult();
				await producer.WaitAsync(TimeSpan.FromSeconds(30));

				lock (observed)
				{
					Assert.Equal(Enumerable.Range(0, LineCount).Select(idx => $"line {idx}"), observed.Select(line => line.Text));
				}
			}
			finally
			{
				subscribed.TrySetResult();
				subscription?.Dispose();
			}
		}
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit
{
	/// <summary>
	/// Covers the scheduling decision as a pure function, and then the loop behaviours that only exist end to end - that
	/// a bad expression fails the boot, that the loop actually fires on its own, and that a pass which throws neither
	/// counts as a success nor takes the service down with it.
	/// </summary>
	[TestClass]
	public class CronServiceTest
	{
		private const string Daily = "0 1 * * *";

		/// <summary>Parses but never occurs, which a five field expression is perfectly able to be.</summary>
		private const string NeverOccurs = "0 0 30 2 *";

		private sealed class TestCronService : CronService
		{
			private readonly Func<CancellationToken, Task> _onRun;
			private readonly bool _enabled;

			public TestCronService(string serviceName, string cronExpression, Func<CancellationToken, Task> onRun, bool enabled = true)
				: base(serviceName, Mock.Of<IOptionsMonitor<JupiterSettings>>(m => m.CurrentValue == new JupiterSettings()), NullLogger<TestCronService>.Instance)
			{
				Expression = cronExpression;
				_onRun = onRun;
				_enabled = enabled;
			}

			public string Expression { get; }

			protected override string CronExpression => Expression;

			protected override bool ShouldStart()
			{
				return _enabled;
			}

			public override Task OnRunAsync(CancellationToken cancellationToken)
			{
				return _onRun(cancellationToken);
			}
		}

		private static DateTime Utc(int year, int month, int day, int hour = 0, int minute = 0, int second = 0)
		{
			return new DateTime(year, month, day, hour, minute, second, DateTimeKind.Utc);
		}

		[TestMethod]
		public void TheNextScheduledOccurrenceIsWhatIsDue()
		{
			Assert.AreEqual(Utc(2026, 9, 2, 1, 0), CronService.GetDueTime(CronSchedule.Parse(Daily), Utc(2026, 9, 1, 1, 0, 5), TimeSpan.Zero, TimeZoneInfo.Utc));
		}

		/// <summary>
		/// The watermark is what makes a coarse tick work. The loop looks about once a minute and so almost never lands on
		/// the exact minute an occurrence names; asking "has an occurrence gone past since the last pass" fires anyway,
		/// where asking "does now match the expression" would miss "0 1 * * *" on most days.
		/// </summary>
		[TestMethod]
		public void AnOccurrenceMissedBetweenTicksIsStillDue()
		{
			DateTime lastAttempt = Utc(2026, 9, 1, 0, 59, 30);
			DateTime now = Utc(2026, 9, 1, 1, 0, 37);

			DateTime? due = CronService.GetDueTime(CronSchedule.Parse(Daily), lastAttempt, TimeSpan.Zero, TimeZoneInfo.Utc);

			Assert.AreEqual(Utc(2026, 9, 1, 1, 0), due);
			Assert.IsTrue(due <= now, "an occurrence that fell between two ticks has to still be due on the later one");
		}

		/// <summary>
		/// The watermark is the moment a pass finished, not the occurrence it ran for, so a pass that overruns its own
		/// schedule runs late instead of immediately running again once for every occurrence it covered. Here a daily
		/// 01:00 pass started on the 1st and did not finish until 02:00 on the 2nd.
		/// </summary>
		[TestMethod]
		public void APassThatOverrunsItsScheduleRunsLateRatherThanCatchingUp()
		{
			DateTime completedAt = Utc(2026, 9, 2, 2, 0);

			DateTime? due = CronService.GetDueTime(CronSchedule.Parse(Daily), completedAt, TimeSpan.Zero, TimeZoneInfo.Utc);

			Assert.AreEqual(Utc(2026, 9, 3, 1, 0), due, "the occurrence the overrunning pass ran through has to be spent, not queued up behind it");
		}

		[TestMethod]
		public void JitterMovesTheDueTimeInsideTheWindow()
		{
			Assert.AreEqual(Utc(2026, 9, 2, 1, 10), CronService.GetDueTime(CronSchedule.Parse(Daily), Utc(2026, 9, 1, 1, 0, 5), TimeSpan.FromMinutes(10), TimeZoneInfo.Utc));
		}

		/// <summary>
		/// An expression that parses but never occurs simply never runs. That is the operator's choice to make - the
		/// alternative, forcing a pass anyway after some interval, would quietly turn a misconfigured schedule into a
		/// working one and hide the mistake.
		/// </summary>
		[TestMethod]
		public void AScheduleThatNeverOccursIsNeverDue()
		{
			Assert.IsNull(CronService.GetDueTime(CronSchedule.Parse(NeverOccurs), Utc(2026, 9, 1, 1, 0), TimeSpan.Zero, TimeZoneInfo.Utc));
		}

		/// <summary>
		/// The point of the zone: one expression means the same hour of the local working day everywhere, and only the
		/// zone differs per region. "0 1 * * *" is 01:00 local in each of these, which is a different UTC instant in
		/// each - and for the European ones a different day.
		/// </summary>
		[TestMethod]
		public void OneExpressionMeansTheSameLocalHourInEveryRegion()
		{
			CronSchedule schedule = CronSchedule.Parse(Daily);
			DateTime lastAttempt = Utc(2026, 9, 1, 12, 0);

			(string ZoneId, DateTime ExpectedUtc)[] regions =
			{
				("Europe/Berlin", Utc(2026, 9, 1, 23, 0)),      // CEST (+2): 01:00 on the 2nd local is 23:00 on the 1st UTC
				("Asia/Seoul", Utc(2026, 9, 1, 16, 0)),         // KST (+9), which has no DST at all
				("America/Los_Angeles", Utc(2026, 9, 2, 8, 0)), // PDT (-7): 01:00 on the 2nd local is 08:00 UTC
				("Asia/Kolkata", Utc(2026, 9, 1, 19, 30)),      // +5:30, to pin that a half hour zone works
				("UTC", Utc(2026, 9, 2, 1, 0)),                 // unset, which has to stay exactly what it did before
			};

			foreach ((string zoneId, DateTime expectedUtc) in regions)
			{
				TimeZoneInfo zone = CronService.FindTimeZone(zoneId);

				DateTime? due = CronService.GetDueTime(schedule, lastAttempt, TimeSpan.Zero, zone);

				Assert.AreEqual(expectedUtc, due, $"\"{Daily}\" in {zoneId} should fire at {expectedUtc:O}");
				Assert.AreEqual(DateTimeKind.Utc, due!.Value.Kind, "the due time is an instant to compare against UtcNow, so it has to come back as UTC");
				Assert.AreEqual(1, TimeZoneInfo.ConvertTimeFromUtc(due.Value, zone).Hour, "every region has to land on 01:00 by its own clock, which is the whole point");
			}
		}

		/// <summary>
		/// The zone shifts when the expression is read, never what the clock says. A schedule that walked local time and
		/// then compared the result against UtcNow would be wrong by the offset in both directions.
		/// </summary>
		[TestMethod]
		public void TheZoneShiftsTheScheduleAndNotTheWatermark()
		{
			// 23:30 UTC is already past 01:00 on the following day in Berlin, so the next occurrence is the day after
			DateTime? due = CronService.GetDueTime(CronSchedule.Parse(Daily), Utc(2026, 9, 1, 23, 30), TimeSpan.Zero, CronService.FindTimeZone("Europe/Berlin"));

			Assert.AreEqual(Utc(2026, 9, 2, 23, 0), due);
		}

		/// <summary>
		/// Spring forward: Berlin's clock goes 02:00 -> 03:00 on 2026-03-29, so a schedule of "30 2 * * *" names a wall
		/// clock time that does not exist that day. The pass has to fire as the clock jumps the gap rather than be
		/// dropped, because losing a run is exactly what a schedule bounding staleness must not do.
		/// </summary>
		[TestMethod]
		public void AnOccurrenceInTheDaylightSavingGapStillFires()
		{
			TimeZoneInfo berlin = CronService.FindTimeZone("Europe/Berlin");
			CronSchedule schedule = CronSchedule.Parse("30 2 * * *");

			// the day before the transition, so the next occurrence lands on the transition day itself
			DateTime? due = CronService.GetDueTime(schedule, Utc(2026, 3, 28, 12, 0), TimeSpan.Zero, berlin);

			Assert.IsNotNull(due);
			Assert.IsTrue(berlin.IsInvalidTime(new DateTime(2026, 3, 29, 2, 30, 0, DateTimeKind.Unspecified)), "the test is meaningless unless 02:30 really is inside the gap that day");

			// 01:00 UTC is the instant Berlin jumps from 02:00 to 03:00
			Assert.AreEqual(Utc(2026, 3, 29, 1, 0), due, "the pass should fire at the moment the clock crosses the gap");
		}

		/// <summary>
		/// Fall back: Berlin's clock repeats 02:00 -> 03:00 on 2026-10-25, so "30 2 * * *" names a wall clock time that
		/// happens twice. It has to fire once, not twice - a rebuild pass running twice in an hour is the cost the whole
		/// change exists to remove.
		/// </summary>
		[TestMethod]
		public void AnAmbiguousOccurrenceFiresOnceNotTwice()
		{
			TimeZoneInfo berlin = CronService.FindTimeZone("Europe/Berlin");
			CronSchedule schedule = CronSchedule.Parse("30 2 * * *");

			Assert.IsTrue(berlin.IsAmbiguousTime(new DateTime(2026, 10, 25, 2, 30, 0, DateTimeKind.Unspecified)), "the test is meaningless unless 02:30 really is ambiguous that day");

			DateTime? first = CronService.GetDueTime(schedule, Utc(2026, 10, 24, 12, 0), TimeSpan.Zero, berlin);
			Assert.AreEqual(Utc(2026, 10, 25, 1, 30), first, "the ambiguous reading resolves to standard time, the second pass of the clock");

			// the watermark then advances past it, so the following occurrence is the next day rather than the repeat
			DateTime? second = CronService.GetDueTime(schedule, first!.Value, TimeSpan.Zero, berlin);
			Assert.AreEqual(Utc(2026, 10, 26, 1, 30), second, "the same wall clock time must not fire again an hour later");
		}

		/// <summary>
		/// An unresolvable zone is refused rather than quietly treated as UTC, which is the failure that would otherwise
		/// go unnoticed - the same message covers a typo and a container with no time zone database, so it names both.
		/// </summary>
		[TestMethod]
		public void AnUnresolvableTimeZoneIsReportedRatherThanFallingBackToUtc()
		{
			Assert.IsFalse(CronService.TryFindTimeZone("Europe/Berlinn", out TimeZoneInfo? _, out string? error));
			Assert.IsNotNull(error);
			StringAssert.Contains(error!, "Europe/Berlinn", StringComparison.Ordinal);
			StringAssert.Contains(error!, "time zone database", StringComparison.Ordinal);

			Assert.Throws<TimeZoneNotFoundException>(() => CronService.FindTimeZone("Europe/Berlinn"));
		}

		/// <summary>
		/// Unset means UTC, so a deployment that does not care about local time is unaffected by any of this.
		/// </summary>
		[TestMethod]
		public void AnUnsetTimeZoneIsUtc()
		{
			foreach (string? unset in new string?[] { null, "", "   " })
			{
				Assert.IsTrue(CronService.TryFindTimeZone(unset, out TimeZoneInfo? zone, out string? _));
				Assert.AreEqual(TimeZoneInfo.Utc, zone);
			}
		}

		/// <summary>
		/// The sleep is bounded at both ends: at a minute so a configuration change lands promptly, and above zero so an
		/// already passed due time cannot spin the loop.
		/// </summary>
		[TestMethod]
		public void TheSleepIsAlwaysBetweenASecondAndAMinute()
		{
			DateTime now = Utc(2026, 9, 1, 1, 0);

			Assert.AreEqual(TimeSpan.FromSeconds(60), CronService.GetSleepDuration(now, now.AddHours(5)));
			Assert.AreEqual(TimeSpan.FromSeconds(60), CronService.GetSleepDuration(now, null));
			Assert.AreEqual(TimeSpan.FromSeconds(5), CronService.GetSleepDuration(now, now.AddSeconds(5)));
			Assert.AreEqual(TimeSpan.FromSeconds(1), CronService.GetSleepDuration(now, now));
			Assert.AreEqual(TimeSpan.FromSeconds(1), CronService.GetSleepDuration(now, now.AddHours(-1)));
		}

		/// <summary>
		/// Validated while starting, not on the first tick. A schedule that only threw when it fired would leave the
		/// service silently never running, and the sole symptom would be work quietly not being done.
		/// </summary>
		[TestMethod]
		public async Task StartingWithAnInvalidExpressionFailsTheBoot()
		{
			await using TestCronService service = new TestCronService("cron-test-invalid", "0 0 1 * * ?", _ => Task.CompletedTask);

			FormatException e = await Assert.ThrowsAsync<FormatException>(() => service.StartAsync(CancellationToken.None));
			StringAssert.Contains(e.Message, "6 fields", StringComparison.Ordinal);
			Assert.IsFalse(service.Running);
		}

		/// <summary>
		/// A deployment that does not use a service must not be failed by its schedule, so a disabled service never
		/// parses its expression.
		/// </summary>
		[TestMethod]
		public async Task ADisabledServiceDoesNotValidateItsExpression()
		{
			await using TestCronService service = new TestCronService("cron-test-disabled", "not a cron expression", _ => Task.CompletedTask, enabled: false);

			await service.StartAsync(CancellationToken.None);

			Assert.IsFalse(service.Running, "a disabled service reports itself as not running, unlike PollingService which reports Running for one");
		}

		/// <summary>
		/// The only test that drives the loop for real, and it covers everything that cannot be reached without it: that
		/// the loop fires on its own, that a pass which throws is neither recorded as a success nor allowed to kill the
		/// service, and that stopping interrupts the sleep rather than waiting it out.
		///
		/// It waits for a real minute boundary, because the finest schedule a five field expression can express is one a
		/// minute - so expect it to take up to that long. Everything else about the scheduling decision is a pure
		/// function above and needs no clock.
		/// </summary>
		[TestMethod]
		[Timeout(150000)]
		public async Task TheLoopFiresOnScheduleAndSurvivesAPassThatThrows()
		{
			int passes = 0;
			await using TestCronService service = new TestCronService("cron-test-loop", "* * * * *", _ =>
			{
				Interlocked.Increment(ref passes);
				throw new InvalidOperationException("the pass failed");
			});

			await service.StartAsync(CancellationToken.None);
			DateTime startedAt = service.LastSuccessUtc;

			DateTime deadline = DateTime.UtcNow.AddSeconds(120);
			while (Volatile.Read(ref passes) == 0 && DateTime.UtcNow < deadline)
			{
				await Task.Delay(100);
			}

			// at least one, not exactly one: the schedule fires every minute, so pinning an exact count would make this
			// depend on the assertions below running inside the same minute
			Assert.IsTrue(Volatile.Read(ref passes) >= 1, "the loop never fired its schedule on its own");
			Assert.AreEqual(startedAt, service.LastSuccessUtc, "a pass that threw must not count as a completed one, or the liveness gauge would report a service that never succeeds as healthy");
			Assert.IsTrue(service.Running, "a pass that threw must not take the service down with it");

			// The loop is asleep until the next minute at this point, so a stop that waited for the sleep instead of
			// cancelling it would take about that long. This is the ordering PollingService gets wrong.
			long stopTimestamp = Stopwatch.GetTimestamp();
			await service.StopAsync(CancellationToken.None);
			TimeSpan stopDuration = Stopwatch.GetElapsedTime(stopTimestamp);

			Assert.IsTrue(stopDuration < TimeSpan.FromSeconds(10), $"stopping took {stopDuration.TotalSeconds:0.0} s, so it waited out the sleep rather than cancelling it");
			Assert.IsFalse(service.Running);
		}
	}
}

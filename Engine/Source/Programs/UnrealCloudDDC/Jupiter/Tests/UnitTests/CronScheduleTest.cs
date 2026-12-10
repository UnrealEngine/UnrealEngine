// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit
{
	/// <summary>
	/// Pins the hand rolled cron parser, with most of the weight on the traps rather than on the happy path: the six
	/// field Quartz form, the day-of-month versus day-of-week combination, and expressions that parse but never occur.
	/// Every instant here is UTC, which is the only time base the schedule supports.
	/// </summary>
	[TestClass]
	public class CronScheduleTest
	{
		private static DateTime Utc(int year, int month, int day, int hour = 0, int minute = 0, int second = 0)
		{
			return new DateTime(year, month, day, hour, minute, second, DateTimeKind.Utc);
		}

		private static DateTime Next(string expression, DateTime afterUtc)
		{
			DateTime? occurrence = CronSchedule.Parse(expression).GetNextOccurrence(afterUtc);
			Assert.IsNotNull(occurrence, $"\"{expression}\" was expected to have an occurrence after {afterUtc:O}");
			return occurrence!.Value;
		}

		[TestMethod]
		public void DailyExpressionFiresOnceADay()
		{
			Assert.AreEqual(Utc(2026, 9, 1, 1, 0), Next("0 1 * * *", Utc(2026, 9, 1, 0, 0)));
			Assert.AreEqual(Utc(2026, 9, 2, 1, 0), Next("0 1 * * *", Utc(2026, 9, 1, 2, 0)));
		}

		/// <summary>
		/// Strictly after, not at or after. The service watermark is set to the moment a pass finished, so an inclusive
		/// result would hand back the occurrence that had just been run and fire it again.
		/// </summary>
		[TestMethod]
		public void AnOccurrenceIsStrictlyAfterTheGivenInstant()
		{
			Assert.AreEqual(Utc(2026, 9, 2, 1, 0), Next("0 1 * * *", Utc(2026, 9, 1, 1, 0)));

			foreach (string expression in new string[] { "0 1 * * *", "* * * * *", "*/15 * * * *", "0 0 1 * *", "@hourly" })
			{
				DateTime after = Utc(2026, 9, 1, 5, 30, 0);
				Assert.IsTrue(Next(expression, after) > after, $"\"{expression}\" returned an occurrence that was not after the given instant");
			}
		}

		/// <summary>
		/// Cron has minute resolution, so seconds in the input are dropped rather than rounded - otherwise a poll landing
		/// at 01:00:30 would push the next daily occurrence out by a whole day.
		/// </summary>
		[TestMethod]
		public void SecondsInTheInputAreIgnored()
		{
			Assert.AreEqual(Utc(2026, 9, 1, 1, 0), Next("0 1 * * *", Utc(2026, 9, 1, 0, 59, 59)));
			Assert.AreEqual(Utc(2026, 9, 1, 6, 0), Next("0 * * * *", Utc(2026, 9, 1, 5, 0, 30)));
		}

		[TestMethod]
		public void StepsRangesAndListsAreSupported()
		{
			Assert.AreEqual(Utc(2026, 9, 1, 5, 15), Next("*/15 * * * *", Utc(2026, 9, 1, 5, 0)));
			Assert.AreEqual(Utc(2026, 9, 1, 6, 0), Next("*/15 * * * *", Utc(2026, 9, 1, 5, 50)));

			// 0-30/10 is 0, 10, 20 and 30, so 05:31 has to roll over to the next hour
			Assert.AreEqual(Utc(2026, 9, 1, 5, 30), Next("0-30/10 * * * *", Utc(2026, 9, 1, 5, 25)));
			Assert.AreEqual(Utc(2026, 9, 1, 6, 0), Next("0-30/10 * * * *", Utc(2026, 9, 1, 5, 31)));

			Assert.AreEqual(Utc(2026, 9, 1, 5, 10), Next("5,10 * * * *", Utc(2026, 9, 1, 5, 7)));
			Assert.AreEqual(Utc(2026, 9, 1, 6, 5), Next("5,10 * * * *", Utc(2026, 9, 1, 5, 11)));

			Assert.AreEqual(Utc(2026, 9, 1, 9, 0), Next("0 9-17 * * *", Utc(2026, 9, 1, 5, 0)));
			Assert.AreEqual(Utc(2026, 9, 2, 9, 0), Next("0 9-17 * * *", Utc(2026, 9, 1, 17, 0)));
		}

		[TestMethod]
		public void AliasesAreSupported()
		{
			Assert.AreEqual(Utc(2026, 9, 2, 0, 0), Next("@daily", Utc(2026, 9, 1, 5, 0)));
			Assert.AreEqual(Utc(2026, 9, 2, 0, 0), Next("@midnight", Utc(2026, 9, 1, 5, 0)));
			Assert.AreEqual(Utc(2026, 9, 1, 6, 0), Next("@hourly", Utc(2026, 9, 1, 5, 30)));
			Assert.AreEqual(Utc(2026, 10, 1, 0, 0), Next("@monthly", Utc(2026, 9, 1, 5, 0)));
			Assert.AreEqual(Utc(2027, 1, 1, 0, 0), Next("@yearly", Utc(2026, 9, 1, 5, 0)));

			// 2026-09-06 is a Sunday, which is what @weekly means
			Assert.AreEqual(Utc(2026, 9, 6, 0, 0), Next("@weekly", Utc(2026, 9, 1, 5, 0)));

			Assert.AreEqual("@daily", CronSchedule.Parse("@daily").Expression, "the expression is reported as written, so logs match the configuration");
		}

		/// <summary>
		/// The single most likely operational mistake here is pasting a Quartz expression, which leads with a seconds
		/// field. Accepting it would shift every field by one and run the job at a plausible but wrong time, so it is
		/// rejected with a message that names the problem rather than just the field count.
		/// </summary>
		[TestMethod]
		public void SixFieldQuartzExpressionsAreRejectedByName()
		{
			Assert.IsFalse(CronSchedule.TryParse("0 0 1 * * ?", out CronSchedule? _, out string? error));
			Assert.IsNotNull(error);
			StringAssert.Contains(error!, "6 fields", StringComparison.Ordinal);
			StringAssert.Contains(error!, "seconds", StringComparison.Ordinal);

			Assert.IsFalse(CronSchedule.TryParse("0 0 0 1 1 *", out CronSchedule? _, out string? sixDigitError));
			StringAssert.Contains(sixDigitError!, "6 fields", StringComparison.Ordinal);
		}

		[TestMethod]
		public void WrongFieldCountsAreRejected()
		{
			Assert.IsFalse(CronSchedule.TryParse("* * * *", out CronSchedule? _, out string? tooFew));
			StringAssert.Contains(tooFew!, "expected 5", StringComparison.Ordinal);

			Assert.IsFalse(CronSchedule.TryParse("* * * * * * *", out CronSchedule? _, out string? tooMany));
			StringAssert.Contains(tooMany!, "expected 5", StringComparison.Ordinal);
		}

		[TestMethod]
		public void EmptyExpressionsAreRejected()
		{
			Assert.IsFalse(CronSchedule.TryParse(null, out CronSchedule? _, out string? _));
			Assert.IsFalse(CronSchedule.TryParse("", out CronSchedule? _, out string? _));
			Assert.IsFalse(CronSchedule.TryParse("   ", out CronSchedule? _, out string? _));
		}

		[TestMethod]
		public void ValuesOutsideTheirFieldAreRejected()
		{
			Assert.IsFalse(CronSchedule.TryParse("60 * * * *", out CronSchedule? _, out string? minute));
			StringAssert.Contains(minute!, "minute", StringComparison.Ordinal);

			Assert.IsFalse(CronSchedule.TryParse("* 24 * * *", out CronSchedule? _, out string? hour));
			StringAssert.Contains(hour!, "hour", StringComparison.Ordinal);

			Assert.IsFalse(CronSchedule.TryParse("* * 0 * *", out CronSchedule? _, out string? dayOfMonth));
			StringAssert.Contains(dayOfMonth!, "day-of-month", StringComparison.Ordinal);

			Assert.IsFalse(CronSchedule.TryParse("* * 32 * *", out CronSchedule? _, out string? _));

			Assert.IsFalse(CronSchedule.TryParse("* * * 13 *", out CronSchedule? _, out string? month));
			StringAssert.Contains(month!, "month", StringComparison.Ordinal);

			Assert.IsFalse(CronSchedule.TryParse("* * * * 8", out CronSchedule? _, out string? dayOfWeek));
			StringAssert.Contains(dayOfWeek!, "day-of-week", StringComparison.Ordinal);
		}

		[TestMethod]
		public void MalformedPartsAreRejected()
		{
			// a zero step would produce an infinite expansion
			Assert.IsFalse(CronSchedule.TryParse("*/0 * * * *", out CronSchedule? _, out string? zeroStep));
			StringAssert.Contains(zeroStep!, "step", StringComparison.Ordinal);

			// "5/2" means "from 5 to the end of the field, every second value" in some crons and is an error in others,
			// so it is refused rather than silently given one of the two meanings
			Assert.IsFalse(CronSchedule.TryParse("5/2 * * * *", out CronSchedule? _, out string? steppedValue));
			StringAssert.Contains(steppedValue!, "ambiguous", StringComparison.Ordinal);

			Assert.IsFalse(CronSchedule.TryParse("22-2 * * * *", out CronSchedule? _, out string? backwards));
			StringAssert.Contains(backwards!, "backwards", StringComparison.Ordinal);

			Assert.IsFalse(CronSchedule.TryParse("* * * * MON", out CronSchedule? _, out string? name));
			StringAssert.Contains(name!, "numeric", StringComparison.Ordinal);

			Assert.IsFalse(CronSchedule.TryParse("1,,2 * * * *", out CronSchedule? _, out string? _));
			Assert.IsFalse(CronSchedule.TryParse("- * * * *", out CronSchedule? _, out string? _));
			Assert.IsFalse(CronSchedule.TryParse("@reboot", out CronSchedule? _, out string? reboot));
			StringAssert.Contains(reboot!, "alias", StringComparison.Ordinal);
			Assert.IsFalse(CronSchedule.TryParse("@nonsense", out CronSchedule? _, out string? _));
		}

		[TestMethod]
		public void ParseThrowsOnAnInvalidExpression()
		{
			FormatException e = Assert.Throws<FormatException>(() => CronSchedule.Parse("0 0 1 * * ?"));
			StringAssert.Contains(e.Message, "6 fields", StringComparison.Ordinal);
		}

		[TestMethod]
		public void SurroundingAndRepeatedWhitespaceIsTolerated()
		{
			Assert.AreEqual(Utc(2026, 9, 1, 1, 0), Next("  0   1  *  *  * ", Utc(2026, 9, 1, 0, 0)));
		}

		/// <summary>
		/// Standard cron ORs the two day fields when both are restricted. "0 0 3 * 1" is therefore the third of the month
		/// OR every Monday - 2026-09-03 is a Thursday, so an implementation that ANDed them would skip it entirely.
		/// </summary>
		[TestMethod]
		public void RestrictedDayFieldsAreOred()
		{
			Assert.AreEqual(Utc(2026, 9, 3, 0, 0), Next("0 0 3 * 1", Utc(2026, 9, 1, 0, 0)));

			CronSchedule schedule = CronSchedule.Parse("0 0 3 * 1");
			DateTime cursor = Utc(2026, 9, 1, 0, 0);
			bool sawDayOfMonth = false;
			bool sawDayOfWeek = false;
			for (int i = 0; i < 10; i++)
			{
				cursor = schedule.GetNextOccurrence(cursor)!.Value;
				Assert.IsTrue(cursor.Day == 3 || cursor.DayOfWeek == DayOfWeek.Monday, $"{cursor:O} is neither the third nor a Monday");
				sawDayOfMonth |= cursor.Day == 3;
				sawDayOfWeek |= cursor.DayOfWeek == DayOfWeek.Monday;
			}

			Assert.IsTrue(sawDayOfMonth && sawDayOfWeek, "both day fields have to contribute occurrences, otherwise one of them is being ignored rather than ORed");
		}

		/// <summary>
		/// The other half of the same rule: when either day field is written as a star they are ANDed instead. A step is
		/// still a star for this purpose, so "*/2" with a day of week restricts to odd days that are also Mondays -
		/// 2026-09-03 is an odd day but a Thursday, so ORing would wrongly return it.
		/// </summary>
		[TestMethod]
		public void AStarredDayFieldIsAndedWithTheOther()
		{
			Assert.AreEqual(Utc(2026, 9, 7, 0, 0), Next("0 0 */2 * 1", Utc(2026, 9, 1, 0, 0)));
			Assert.AreEqual(Utc(2026, 9, 21, 0, 0), Next("0 0 */2 * 1", Utc(2026, 9, 7, 0, 0)));

			// the ordinary case, one day field starred: every Monday, and every Sunday
			Assert.AreEqual(Utc(2026, 9, 7, 0, 0), Next("0 0 * * 1", Utc(2026, 9, 1, 0, 0)));
			Assert.AreEqual(Utc(2026, 9, 15, 0, 0), Next("0 0 15 * *", Utc(2026, 9, 1, 0, 0)));
		}

		/// <summary>
		/// 7 and 0 both mean Sunday. Rejecting 7 would fail a service boot over an expression every other cron accepts.
		/// </summary>
		[TestMethod]
		public void SundayCanBeWrittenAsSevenOrZero()
		{
			Assert.AreEqual(Utc(2026, 9, 6, 0, 0), Next("0 0 * * 0", Utc(2026, 9, 1, 0, 0)));
			Assert.AreEqual(Utc(2026, 9, 6, 0, 0), Next("0 0 * * 7", Utc(2026, 9, 1, 0, 0)));

			// and as the end of a range, which is where the folding is easiest to get wrong
			Assert.AreEqual(Utc(2026, 9, 4, 0, 0), Next("0 0 * * 5-7", Utc(2026, 9, 1, 0, 0)));
		}

		[TestMethod]
		public void ShortMonthsAreSkippedRatherThanClamped()
		{
			// April has 30 days, so the 31st has to roll all the way into May
			Assert.AreEqual(Utc(2026, 5, 31, 0, 0), Next("0 0 31 * *", Utc(2026, 4, 1, 0, 0)));
		}

		[TestMethod]
		public void LeapDaysAreFound()
		{
			Assert.AreEqual(Utc(2028, 2, 29, 0, 0), Next("0 0 29 2 *", Utc(2026, 9, 1, 0, 0)));
		}

		/// <summary>
		/// The longest gap any matchable expression can have, and so what the search bound has to cover: 2100 is divisible
		/// by 100 but not 400, so it is not a leap year and Feb 29 jumps straight from 2096 to 2104. A five year bound
		/// returned null here, which would have made a perfectly valid schedule look like one that never occurs.
		/// </summary>
		[TestMethod]
		public void LeapDaysAreFoundAcrossACenturyThatIsNotALeapYear()
		{
			Assert.AreEqual(Utc(2104, 2, 29, 0, 0), Next("0 0 29 2 *", Utc(2097, 6, 1, 0, 0)));
		}

		/// <summary>
		/// A legal expression can still never occur, and the search has to end rather than run to DateTime.MaxValue.
		/// </summary>
		[TestMethod]
		public void AnExpressionThatNeverOccursReturnsNull()
		{
			Assert.IsNull(CronSchedule.Parse("0 0 30 2 *").GetNextOccurrence(Utc(2026, 9, 1, 0, 0)));
		}

		[TestMethod]
		public void SearchingFromTheEndOfTimeReturnsNull()
		{
			Assert.IsNull(CronSchedule.Parse("0 1 * * *").GetNextOccurrence(DateTime.MaxValue));
		}

		/// <summary>
		/// Every pod runs with TZ unset, so TimeZoneInfo.Local is UTC everywhere. A local instant is refused rather than
		/// quietly treated as UTC, because that is exactly the failure that would stay invisible.
		/// </summary>
		[TestMethod]
		public void LocalInstantsAreRejected()
		{
			Assert.Throws<ArgumentException>(() => CronSchedule.Parse("0 1 * * *").GetNextOccurrence(DateTime.SpecifyKind(Utc(2026, 9, 1), DateTimeKind.Local)));
		}

		[TestMethod]
		public void EveryMinuteExpressionAdvancesOneMinuteAtATime()
		{
			CronSchedule schedule = CronSchedule.Parse("* * * * *");
			DateTime cursor = Utc(2026, 9, 1, 23, 57);
			List<DateTime> occurrences = new List<DateTime>();
			for (int i = 0; i < 4; i++)
			{
				cursor = schedule.GetNextOccurrence(cursor)!.Value;
				occurrences.Add(cursor);
			}

			CollectionAssert.AreEqual(
				new List<DateTime> { Utc(2026, 9, 1, 23, 58), Utc(2026, 9, 1, 23, 59), Utc(2026, 9, 2, 0, 0), Utc(2026, 9, 2, 0, 1) },
				occurrences);
		}
	}
}

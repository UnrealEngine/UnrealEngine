// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Globalization;

namespace Jupiter
{
	/// <summary>
	/// A parsed standard five field cron expression - minute, hour, day of month, month, day of week.
	///
	/// This is deliberately hand rolled rather than taken from a package.
	///
	/// It carries no timezone of its own: <see cref="GetNextOccurrence"/> walks whatever clock it is handed and answers
	/// on that same clock. <see cref="CronService"/> is what converts a schedule into the zone named by
	/// <see cref="JupiterSettings.ScheduleTimeZone"/>, and it owns the two daylight saving cases that come with reading a
	/// wall clock: a time that does not exist on the day the clock jumps forward, and one that happens twice when it
	/// jumps back.
	/// </summary>
	public sealed class CronSchedule
	{
		/// <summary>
		/// Longest span searched before <see cref="GetNextOccurrence"/> gives up. An expression can parse and still never
		/// match - "30th of February" is the classic - so the search has to be bounded. The longest gap a matchable
		/// expression can have is a leap day across a century that is not a leap year, which is eight years
		/// (2096-02-29 to 2104-02-29, since 2100 is divisible by 100 but not 400). Nine covers that, so anything not
		/// matched inside it genuinely never will.
		/// </summary>
		private const int SearchYears = 9;

		private const int MinuteMin = 0;
		private const int MinuteMax = 59;
		private const int HourMin = 0;
		private const int HourMax = 23;
		private const int DayOfMonthMin = 1;
		private const int DayOfMonthMax = 31;
		private const int MonthMin = 1;
		private const int MonthMax = 12;
		private const int DayOfWeekMin = 0;

		/// <summary>
		/// 7 is accepted as a second spelling of Sunday and folded onto 0 after parsing. Both spellings are in wide use and
		/// rejecting one would fail a service boot over an expression that every other cron accepts.
		/// </summary>
		private const int DayOfWeekMax = 7;

		private readonly ulong _minutes;
		private readonly ulong _hours;
		private readonly ulong _daysOfMonth;
		private readonly ulong _months;
		private readonly ulong _daysOfWeek;

		/// <summary>
		/// Whether the day of month and day of week fields were written as a star. This is not the same question as
		/// "does the field match every value" - see <see cref="DayMatches"/> for why the distinction decides whether the
		/// two fields are combined with AND or with OR.
		/// </summary>
		private readonly bool _dayOfMonthIsStar;
		private readonly bool _dayOfWeekIsStar;

		private readonly string _expression;

		private CronSchedule(string expression, ulong minutes, ulong hours, ulong daysOfMonth, ulong months, ulong daysOfWeek, bool dayOfMonthIsStar, bool dayOfWeekIsStar)
		{
			_expression = expression;
			_minutes = minutes;
			_hours = hours;
			_daysOfMonth = daysOfMonth;
			_months = months;
			_daysOfWeek = daysOfWeek;
			_dayOfMonthIsStar = dayOfMonthIsStar;
			_dayOfWeekIsStar = dayOfWeekIsStar;
		}

		/// <summary>
		/// The expression this schedule was parsed from, as written.
		/// </summary>
		public string Expression => _expression;

		/// <summary>
		/// Parses a cron expression, throwing if it is not one. Call this while the service is starting so a bad
		/// expression fails the boot; a schedule that only throws on its first tick would instead never run, and the sole
		/// symptom would be work quietly not happening.
		/// </summary>
		/// <exception cref="FormatException">The expression is not a supported cron expression.</exception>
		public static CronSchedule Parse(string expression)
		{
			if (!TryParse(expression, out CronSchedule? schedule, out string? error))
			{
				throw new FormatException($"Invalid cron expression: {error}");
			}

			return schedule!;
		}

		/// <summary>
		/// Parses a cron expression, reporting why it failed rather than throwing. <paramref name="error"/> always names
		/// the offending field and value, because the caller that reloads a schedule from configuration can only log it.
		/// </summary>
		public static bool TryParse(string? expression, out CronSchedule? schedule, out string? error)
		{
			schedule = null;
			error = null;

			if (string.IsNullOrWhiteSpace(expression))
			{
				error = "the expression is empty";
				return false;
			}

			string original = expression!.Trim();
			string toParse = original;

			if (original.StartsWith("@", StringComparison.Ordinal) && !TryExpandAlias(original, out toParse, out error))
			{
				return false;
			}

			string[] fields = toParse.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
			if (fields.Length != 5)
			{
				if (fields.Length == 6)
				{
					// worth its own message: a 6 field expression is the Quartz form, which leads with a seconds field, so
					// accepting it by ignoring the extra field would shift every field by one and silently run the job at
					// the wrong time rather than fail
					error = $"\"{original}\" has 6 fields. Only the standard 5 field form is supported (minute hour day-of-month month day-of-week). A 6 field expression is the Quartz form that leads with seconds - drop the leading field";
				}
				else
				{
					error = $"\"{original}\" has {fields.Length} fields, expected 5 (minute hour day-of-month month day-of-week)";
				}

				return false;
			}

			if (!TryParseField(fields[0], "minute", MinuteMin, MinuteMax, out ulong minutes, out error)
				|| !TryParseField(fields[1], "hour", HourMin, HourMax, out ulong hours, out error)
				|| !TryParseField(fields[2], "day-of-month", DayOfMonthMin, DayOfMonthMax, out ulong daysOfMonth, out error)
				|| !TryParseField(fields[3], "month", MonthMin, MonthMax, out ulong months, out error)
				|| !TryParseField(fields[4], "day-of-week", DayOfWeekMin, DayOfWeekMax, out ulong daysOfWeek, out error))
			{
				return false;
			}

			// fold the second spelling of Sunday onto the one DateTime.DayOfWeek uses
			if ((daysOfWeek & (1UL << DayOfWeekMax)) != 0)
			{
				daysOfWeek &= ~(1UL << DayOfWeekMax);
				daysOfWeek |= 1UL;
			}

			schedule = new CronSchedule(original, minutes, hours, daysOfMonth, months, daysOfWeek,
				fields[2][0] == '*', fields[4][0] == '*');
			return true;
		}

		/// <summary>
		/// The first occurrence strictly after <paramref name="after"/>, or null if the expression has none inside
		/// <see cref="SearchYears"/> years. Cron has minute resolution, so anything below a minute in the input is
		/// dropped and the search starts at the following minute.
		///
		/// The schedule carries no timezone of its own: it walks whatever clock the caller hands it and returns a
		/// reading on that same clock. A caller wanting local time shifts into it before calling and back out after.
		/// </summary>
		/// <param name="after">A UTC instant, or an unspecified wall clock reading. A local one is rejected rather than
		/// converted, because every pod runs with TZ unset and would silently treat it as UTC.</param>
		public DateTime? GetNextOccurrence(DateTime after)
		{
			if (after.Kind == DateTimeKind.Local)
			{
				throw new ArgumentException("Cron schedules carry no timezone, pass a UTC instant or an unspecified wall clock reading rather than a local one", nameof(after));
			}

			try
			{
				DateTime candidate = new DateTime(after.Year, after.Month, after.Day, after.Hour, after.Minute, 0, after.Kind).AddMinutes(1);

				DateTime limit = DateTime.MaxValue;
				if (candidate.Year <= DateTime.MaxValue.Year - SearchYears)
				{
					limit = candidate.AddYears(SearchYears);
				}

				// skipping a whole month, day or hour at a time rather than stepping minutes keeps the worst case (an
				// expression that never matches) to a few thousand iterations instead of a few million
				while (candidate < limit)
				{
					if ((_months & (1UL << candidate.Month)) == 0)
					{
						candidate = new DateTime(candidate.Year, candidate.Month, 1, 0, 0, 0, candidate.Kind).AddMonths(1);
						continue;
					}

					if (!DayMatches(candidate))
					{
						candidate = candidate.Date.AddDays(1);
						continue;
					}

					if ((_hours & (1UL << candidate.Hour)) == 0)
					{
						candidate = candidate.Date.AddHours(candidate.Hour + 1);
						continue;
					}

					if ((_minutes & (1UL << candidate.Minute)) == 0)
					{
						candidate = candidate.AddMinutes(1);
						continue;
					}

					return candidate;
				}
			}
			catch (ArgumentOutOfRangeException)
			{
				// walked off the end of DateTime, which means there is no next occurrence
			}

			return null;
		}

		public override string ToString()
		{
			return _expression;
		}

		/// <summary>
		/// Day of month and day of week are combined the way standard cron combines them: if both fields are restricted a
		/// day matches when EITHER does, and if either field is a star they are ANDed instead - which is a no-op for the
		/// star side. So "0 0 1 * 1" is the first of the month OR every Monday, not only Mondays that fall on the first.
		/// This surprises nearly everyone, and is why the two star flags are recorded at parse time.
		/// </summary>
		private bool DayMatches(DateTime candidate)
		{
			bool dayOfMonthMatches = (_daysOfMonth & (1UL << candidate.Day)) != 0;
			bool dayOfWeekMatches = (_daysOfWeek & (1UL << (int)candidate.DayOfWeek)) != 0;

			if (_dayOfMonthIsStar || _dayOfWeekIsStar)
			{
				return dayOfMonthMatches && dayOfWeekMatches;
			}

			return dayOfMonthMatches || dayOfWeekMatches;
		}

		private static bool TryExpandAlias(string alias, out string expanded, out string? error)
		{
			error = null;

			switch (alias.ToUpperInvariant())
			{
				case "@YEARLY":
				case "@ANNUALLY":
					expanded = "0 0 1 1 *";
					return true;
				case "@MONTHLY":
					expanded = "0 0 1 * *";
					return true;
				case "@WEEKLY":
					expanded = "0 0 * * 0";
					return true;
				case "@DAILY":
				case "@MIDNIGHT":
					expanded = "0 0 * * *";
					return true;
				case "@HOURLY":
					expanded = "0 * * * *";
					return true;
				default:
					expanded = alias;
					error = $"\"{alias}\" is not a supported alias, use one of @yearly, @annually, @monthly, @weekly, @daily, @midnight, @hourly or a five field expression";
					return false;
			}
		}

		private static bool TryParseField(string field, string fieldName, int min, int max, out ulong bits, out string? error)
		{
			bits = 0;
			error = null;

			foreach (string part in field.Split(','))
			{
				if (!TryParsePart(part, field, fieldName, min, max, ref bits, out error))
				{
					return false;
				}
			}

			return true;
		}

		private static bool TryParsePart(string part, string field, string fieldName, int min, int max, ref ulong bits, out string? error)
		{
			error = null;

			string rangeText = part;
			int step = 1;

			int slash = part.IndexOf('/', StringComparison.Ordinal);
			if (slash >= 0)
			{
				rangeText = part.Substring(0, slash);
				string stepText = part.Substring(slash + 1);
				// Bounded above as well as below. A step wider than the field is meaningless, and left unchecked the
				// expansion loop below can overflow its counter into negative values and never terminate.
				if (!TryParseNumber(stepText, out step) || step < 1 || step > max - min + 1)
				{
					error = $"the {fieldName} field \"{field}\" has an invalid step \"{stepText}\", a step has to be a whole number between 1 and {max - min + 1}";
					return false;
				}

				if (rangeText != "*" && rangeText.IndexOf('-', StringComparison.Ordinal) < 0)
				{
					// "5/2" means "every second value from 5 to the end of the field" in some crons and is an error in
					// others, so it is rejected rather than given one of the two meanings silently
					error = $"the {fieldName} field \"{field}\" applies a step to the single value \"{rangeText}\", which is ambiguous - write it as a range, for example \"{rangeText}-{max}/{step}\", or as \"*/{step}\"";
					return false;
				}
			}

			int first;
			int last;
			if (rangeText == "*")
			{
				first = min;
				last = max;
			}
			else
			{
				int dash = rangeText.IndexOf('-', StringComparison.Ordinal);
				if (dash < 0)
				{
					if (!TryParseNumber(rangeText, out first))
					{
						error = $"the {fieldName} field \"{field}\" contains \"{rangeText}\", which is not a number. Names such as MON or JAN are not supported, use the numeric form";
						return false;
					}

					last = first;
				}
				else
				{
					string firstText = rangeText.Substring(0, dash);
					string lastText = rangeText.Substring(dash + 1);
					if (!TryParseNumber(firstText, out first) || !TryParseNumber(lastText, out last))
					{
						error = $"the {fieldName} field \"{field}\" contains the malformed range \"{rangeText}\". Names such as MON or JAN are not supported, use the numeric form";
						return false;
					}

					if (last < first)
					{
						error = $"the {fieldName} field \"{field}\" contains \"{rangeText}\", which runs backwards. Ranges that wrap past the end of the field are not supported, write them as two comma separated ranges";
						return false;
					}
				}
			}

			if (first < min || last > max)
			{
				error = $"the {fieldName} field \"{field}\" contains \"{rangeText}\", which is outside the allowed range {min}-{max}";
				return false;
			}

			for (int value = first; value <= last; value += step)
			{
				bits |= 1UL << value;
			}

			return true;
		}

		private static bool TryParseNumber(string text, out int value)
		{
			value = 0;

			if (text.Length == 0)
			{
				return false;
			}

			foreach (char c in text)
			{
				if (c < '0' || c > '9')
				{
					return false;
				}
			}

			return int.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out value);
		}
	}
}

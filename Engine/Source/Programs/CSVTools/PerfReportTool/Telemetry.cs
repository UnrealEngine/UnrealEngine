// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Analytics.PerformanceTrends;
using EpicGames.Horde;
using Microsoft.Extensions.DependencyInjection;
using PerfSummaries;
using System;
using System.Collections;
using System.Collections.Generic;
using System.Linq;
using System.Net.Http;
using System.Threading.Tasks;

namespace PerfReportTool
{
	/// <summary>
	/// Telemetry class used to emit telemetry events for PerfReportTool.
	/// </summary>
	internal static class Telemetry
	{
		private static object _lock = new object();
		private const string DefaultAppId = "Horde";
		private const int DefaultAppVersion = 1;
		private const string DefaultAppEnvironment = "Dev";
		private const string EventName = "State.Performance";
		private const string DefaultSummaryTableName = "default";
		private static ServiceProvider _serviceProvider = null;
		private static IHordeClient _hordeClient = null;
		private static HordeHttpClient _hordeHttpClient = null;
		private readonly static List<Task<bool>> _queuedRequests = new List<Task<bool>>(16);

		/// <summary>
		/// Gets the HordeClient used to create Horde Http Clients.
		/// </summary>
		internal static IHordeClient HordeClient
		{
			get
			{
				if (_hordeClient == null)
				{
					if (_serviceProvider == null)
					{
						Uri defaultServer = HordeOptions.GetDefaultServerUrl() ?? HordeOptions.GetServerUrlFromEnvironment();

						if (defaultServer == null)
						{
							Console.WriteLine("Unable to construct HttpClient due to invalid default server.");
							return null;
						}

						ServiceCollection services = new();
						services.AddHorde(o => o.ServerUrl = defaultServer);
						_serviceProvider = services.BuildServiceProvider();
					}

					_hordeClient = _serviceProvider.GetRequiredService<IHordeClient>();
				}

				return _hordeClient;
			}
		}

		/// <summary>
		/// Gets the Horde Http Client used to emit events.
		/// </summary>
		internal static HordeHttpClient HordeHttpClient
		{
			get
			{
				if (_hordeHttpClient == null)
				{
					IHordeClient client = HordeClient;
					if (client != null)
					{
						_hordeHttpClient = HordeClient.CreateHttpClient();
					}
				}

				return _hordeHttpClient;
			}
		}

		/// <summary>
		/// Flushes all telemetry events that have been queued.
		/// </summary>
		internal static void Flush()
		{
			Console.WriteLine("Flushing {0} telemetry events.", _queuedRequests.Count);

			if (_queuedRequests.Count == 0)
			{
				return;
			}

			Task[] tasks;
			lock (_lock)
			{
				tasks = _queuedRequests.ToArray();
				_queuedRequests.Clear();
			}

			try
			{
				Task.WhenAll(tasks).GetAwaiter().GetResult();
			}
			catch
			{
				Console.WriteLine("A task falted while awaiting all queued telemetry tasks.");
			}

			int succeeded = 0;
			int failed = 0;

			foreach (Task task in tasks)
			{
				if (task.IsCompletedSuccessfully)
				{
					succeeded++;
				}
				else if (task.IsFaulted || task.IsCanceled)
				{
					failed++;

					if(task.Exception != null)
					{
						foreach(Exception ex in task.Exception.Flatten().InnerExceptions)
						{
							Console.WriteLine("Nested task exception: {0}", ex);
						}
					}
				}
			}

			Console.WriteLine("Telemetry flush complete. Succeeded: {0}, Failed: {1}", succeeded, failed);
		}

		/// <summary>
		/// Releases underlying singletons for the Telemetry helper.
		/// </summary>
		internal static void Dispose()
		{
			if (_serviceProvider != null)
			{
				_serviceProvider.DisposeAsync().AsTask().GetAwaiter().GetResult();
				_serviceProvider = null;

				// This is disposed as a part of the service provider.
				_hordeClient = null;
			}

			if (_hordeHttpClient != null)
			{
				_hordeHttpClient.Dispose();
				_hordeHttpClient = null;
			}
		}

		#region -- SumamryTableRowData --

		/// <summary>
		/// Posts a rowData data's SummaryTableMetric to the Horde event stream, asynchronously.
		/// </summary>
		/// <param name="rowData">The rowData data to post.</param>
		/// <returns>True if telemetry was emitted successfully, false otherwise.</returns>
		internal async static Task<bool> PostSummaryTableMetricEventAsync(SummaryTableRowData rowData)
		{
			if (HordeClient == null)
			{
				Console.WriteLine("Skipping emission of rowData due to invalid HttpClient.");
				return false;
			}

			Hashtable telemetryPayload = null;

			try
			{
				telemetryPayload = CreatePayload(rowData);
			}
			catch (InvalidOperationException ex)
			{
				Console.WriteLine("Skipping emission of rowData due to invalid payload construction. Exception: {0}", ex.Message);
				return false;
			}

			return await EmitPayloadsAsync([telemetryPayload]);
		}

		/// <summary>
		/// Enqueues a task to posts a rowData data's SummaryTableMetric to the Horde event stream.
		/// </summary>
		/// <param name="rowData">The rowData data to post.</param>
		/// <returns>A readonly list containing the queued tasks.</returns>
		internal static IReadOnlyList<Task<bool>> EnqueuePostSummaryTableMetricEvent(SummaryTableRowData rowData)
		{
			if (HordeClient == null)
			{
				Console.WriteLine("Skipping emission of rowData due to invalid HttpClient.");
				return _queuedRequests;
			}

			lock (_lock)
			{
				_queuedRequests.Add(PostSummaryTableMetricEventAsync(rowData));
			}

			return _queuedRequests;
		}

		/// <summary>
		/// Posts a rowData data's SummaryTableMetric to the Horde event stream.
		/// </summary>
		/// <param name="rowData">The rowData data to post.</param>
		/// <returns>True if telemetry was emitted successfully, false otherwise.</returns>
		internal static bool PostSummaryTableMetricEvent(SummaryTableRowData rowData)
		{
			if (HordeClient == null)
			{
				Console.WriteLine("Skipping emission of rowData due to invalid HttpClient.");
				return false;
			}

			Hashtable telemetryPayload = null;

			try
			{
				telemetryPayload = CreatePayload(rowData);
			}
			catch (InvalidOperationException ex)
			{
				Console.WriteLine("Skipping emission of rowData due to invalid payload construction. Exception: {0}", ex.Message);
				return false;
			}

			return EmitPayloadsAsync([telemetryPayload]).GetAwaiter().GetResult();
		}

		private static Hashtable CreatePayload(SummaryTableRowData rowData)
		{
			Dictionary<string, dynamic> jsonDict = rowData.ToJsonDict(false, false);
			string metadataMetricKey = SummaryTableElement.Type.CsvMetadata.ToString();
			dynamic metadataMetric;

			string summaryTableMetricKey = SummaryTableElement.Type.SummaryTableMetric.ToString();
			dynamic summaryTableMetric;

			if (!jsonDict.TryGetValue(summaryTableMetricKey, out summaryTableMetric))
			{
				return null;
			}

			if (summaryTableMetric == null)
			{
				return null;
			}

			if (!jsonDict.TryGetValue(metadataMetricKey, out metadataMetric))
			{
				return null;
			}

			if (metadataMetric == null)
			{
				return null;
			}

			// Create resulting payload
			// - Coalesce the metric data into the telemetry payload
			// - Filter the telemetry payload of everything except the minimal metadata schema
			// - Coalesce the summary items into the telemetry payload
			// - Annotate the event as a global payload
			Hashtable telemetryPayload = [];

			CoalesceDictionary(metadataMetric, telemetryPayload);

			telemetryPayload = StandardTelemetryMetadata.CreateFilteredHashtable(telemetryPayload);

			CoalesceDictionary(summaryTableMetric, telemetryPayload);

			telemetryPayload["EventName"] = $"{EventName}.Global";
			telemetryPayload = StandardTelemetryMetadata.SanitizeHashtable(telemetryPayload);
			return telemetryPayload;
		}

		private static void CoalesceDictionary(dynamic summaryTableEntry, Hashtable telemetryPayload)
		{
			// Coalesce summary table metric values into telemetry payload via IDictionary || IDictionary<string,TValue> interfaces.
			if (summaryTableEntry is IDictionary)
			{
				foreach (dynamic kvp in summaryTableEntry)
				{
					telemetryPayload[kvp.Key] = kvp.Value;
				}
			}
			else if (summaryTableEntry is IDictionary<string, object> stringKeyGenericDict)
			{
				foreach (KeyValuePair<string, object> kvp in stringKeyGenericDict)
				{
					telemetryPayload[kvp.Key] = kvp.Value;
				}
			}
			else
			{
				throw new InvalidOperationException("SummaryTable entry must be a dictionary or Dictionary<string, object>.");
			}
		}

		#endregion -- SummaryTableRowData --

		#region -- SummaryTable --

		/// <summary>
		/// Enqueues a task to posts an entire summary table to the Horde event stream.
		/// </summary>
		/// <param name="summaryTableName">The name of the table.</param>
		/// <param name="tableData">The table to post as an event.</param>
		/// <param name="isCollated">If the table represents collated data or not.</param>
		/// <returns>A readonly list containing the queued tasks.</returns>
		internal static IReadOnlyList<Task<bool>> EnqueuePostSummaryTableMetricEvent(string summaryTableName, SummaryTable tableData, bool isCollated)
		{
			if (String.IsNullOrEmpty(summaryTableName))
			{
				summaryTableName = DefaultSummaryTableName;
			}

			IList<Hashtable> emissionPayloads = new List<Hashtable>(16);

			foreach (IEnumerable<KeyValuePair<SummaryTableColumn, dynamic>> rowData in tableData.EnumerateTableDataByRow())
			{
				Hashtable telemetryPayload = [];

				foreach (KeyValuePair<SummaryTableColumn, dynamic> cell in rowData)
				{
					SummaryTableColumn col = cell.Key;
					dynamic val = cell.Value;

					telemetryPayload[col.name] = val;
				}

				telemetryPayload["EventName"] = $"{EventName}.{summaryTableName}";
				telemetryPayload["Collated"] = isCollated;

				emissionPayloads.Add(telemetryPayload);
			}

			lock (_lock)
			{
				_queuedRequests.Add(EmitPayloadsAsync(emissionPayloads.ToArray()));
			}

			return _queuedRequests;
		}

		#endregion -- SummaryTable

		#region -- Payload Emission --

		private static async Task<bool> EmitPayloadsAsync(Hashtable[] telemetryPayloads)
		{
			if (telemetryPayloads == null || telemetryPayloads.Length == 0)
			{
				return false;
			}

			try
			{
				using HttpResponseMessage response = await HordeHttpClient.PostTelemetryAsync(DefaultAppId, DefaultAppVersion, DefaultAppEnvironment, telemetryPayloads);

				if (response == null)
				{
					return false;
				}

				bool isSuccessStatusCode = response.IsSuccessStatusCode;
				return isSuccessStatusCode;
			}
			catch (Exception ex)
			{
				Console.WriteLine("Encountered an exception while posting event. Exception: {0}", ex.Message);
				return false;
			}
		}

		#endregion -- Payload Emission --
	}
}
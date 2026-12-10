// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;

namespace EpicGames.Perforce;

/// <summary>
/// Reads the local Perforce tickets file
/// </summary>
public static partial class PerforceTickets
{
	[GeneratedRegex(@"^(?<server>[^=]+)=(?<user>[^:]+):(?<ticket>.+)$")]
	private static partial Regex TicketLineRegex();

	/// <summary>
	/// Gets the location of the tickets file
	/// </summary>
	/// <param name="environment">Environment to read P4TICKETS from</param>
	public static FileReference GetFileLocation(IPerforceEnvironment environment)
	{
		string? ticketsValue = environment.GetValue("P4TICKETS");
		if (!String.IsNullOrEmpty(ticketsValue))
		{
			return new FileReference(Path.GetFullPath(ticketsValue));
		}

		string homeDir = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
		return FileReference.Combine(new DirectoryReference(homeDir), RuntimeInformation.IsOSPlatform(OSPlatform.Windows) ? "p4tickets.txt" : ".p4tickets");
	}

	/// <summary>
	/// Reads the tickets file
	/// </summary>
	/// <param name="environment">Environment to read P4TICKETS from</param>
	/// <param name="cancellationToken">Token used to cancel the operation</param>
	/// <returns>The tickets, or an empty list if the file does not exist</returns>
	/// <exception cref="FormatException">A line in the file is not a ticket</exception>
	public static async Task<IReadOnlyList<PerforceTicket>> ReadAsync(IPerforceEnvironment environment, CancellationToken cancellationToken = default)
	{
		try
		{
			return Parse(await FileReference.ReadAllLinesAsync(GetFileLocation(environment), cancellationToken));
		}
		catch (Exception ex) when (ex is FileNotFoundException || ex is DirectoryNotFoundException)
		{
			return [];
		}
	}

	/// <summary>
	/// Parses tickets file lines of the form 'server=user:ticket'
	/// </summary>
	/// <param name="lines">Lines to parse</param>
	/// <returns>The parsed tickets. Blank lines are skipped.</returns>
	/// <exception cref="FormatException">A line is not a ticket</exception>
	public static IReadOnlyList<PerforceTicket> Parse(IEnumerable<string> lines)
	{
		List<PerforceTicket> tickets = [];

		int lineNumber = 0;
		foreach (string line in lines)
		{
			lineNumber++;
			if (String.IsNullOrWhiteSpace(line))
			{
				continue;
			}

			Match match = TicketLineRegex().Match(line.Trim());
			if (!match.Success)
			{
				// The line is not in the message because it can contain a ticket
				throw new FormatException($"Line {lineNumber} of the tickets file is not in the form 'server=user:ticket'");
			}

			tickets.Add(new PerforceTicket(match.Groups["server"].Value, match.Groups["user"].Value, match.Groups["ticket"].Value));
		}

		return tickets;
	}
}

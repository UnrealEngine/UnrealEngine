// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The Perforce kind of <see cref="TravelPackage"/> — the boarding-pass JSON written to disk and passed
/// unchanged to deploy.exe via --ticket. The typed <see cref="Stream"/> (and other display fields) are parsed
/// from the ticket for the card/summary; deploy targeting reads the raw ticket, so <see cref="TravelPackage.RawJson"/>
/// stays authoritative.
/// </summary>
record BoardingPass(string Identifier, string RawJson, string Stream) : TravelPackage(Identifier, RawJson)
{
	public BoardingPassParameters Parameters { get; init; } = BoardingPassParameters.Empty;

	public override IReadOnlyList<Facet> Facets =>
		string.IsNullOrWhiteSpace(Stream) ? [] : [StreamFacet(Stream)];

	/// <summary>One deploy leg, depending on nothing and carrying no config — deploy.exe targets from the ticket in
	/// <see cref="TravelPackage.RawJson"/>, so the leg declares no payload of its own.</summary>
	public override IReadOnlyList<DeclaredLeg> Legs =>
		[new DeclaredLeg("deploy", "deploy", Array.Empty<string>(), null)];

	/// <summary>The generic stream facet (category <c>Stream</c>, label = the stream's leaf) — the catalog listing
	/// and the journey record share this one projection so their facets match.</summary>
	public static Facet StreamFacet(string stream) => new Facet("Stream", stream, ShortStreamLabel(stream));

	// The leaf of a depot stream path (e.g. //Fortnite/Main -> Main) — the facet's display label.
	static string ShortStreamLabel(string stream)
	{
		int slash = stream.LastIndexOf('/');
		return slash >= 0 && slash < stream.Length - 1 ? stream.Substring(slash + 1) : stream;
	}
}

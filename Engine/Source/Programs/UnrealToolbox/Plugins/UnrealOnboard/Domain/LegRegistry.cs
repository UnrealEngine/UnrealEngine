// Copyright Epic Games, Inc. All Rights Reserved.

using System.Reflection;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The closed, exact mapping from a <see cref="DeclaredLeg.Type"/> to the registered <see cref="ILeg"/> that
/// implements it (D-LC-9) — a keyed lookup, not a poll over candidates. Keys are read off each already-constructed
/// instance's own type via <see cref="LegTypeAttribute"/>; nothing here scans assemblies, so a leg type reaches the
/// registry only by being DI-registered.
/// <para>
/// Built per flight-plan launch from a fresh <see cref="ILeg"/> resolution: leg types are registered transient
/// because a leg instance is one flight-plan session's form section, so a longer-lived registry would hand every
/// session the same instance and carry one session's edits into the next.
/// </para>
/// </summary>
sealed class LegRegistry
{
	readonly Dictionary<string, ILeg> _byType;

	LegRegistry(Dictionary<string, ILeg> byType) => _byType = byType;

	/// <summary>
	/// Keys the given instances by the <see cref="LegTypeAttribute"/> on each one's type.
	/// </summary>
	/// <exception cref="LegRegistrationException">
	/// Two instances share a key, or an instance's type carries no <see cref="LegTypeAttribute"/> — either way a
	/// registration bug, which leaves a leg type ambiguous or unreachable.
	/// </exception>
	public static LegRegistry Build(IEnumerable<ILeg> legs)
	{
		Dictionary<string, ILeg> byType = new Dictionary<string, ILeg>();
		foreach (ILeg leg in legs)
		{
			LegTypeAttribute? declared = leg.GetType().GetCustomAttribute<LegTypeAttribute>();
			if (declared == null)
			{
				throw new LegRegistrationException($"Leg type '{leg.GetType().FullName}' carries no [LegType] attribute, so no declared leg can name it.");
			}

			if (byType.TryGetValue(declared.Type, out ILeg? registered))
			{
				throw new LegRegistrationException($"Leg type key '{declared.Type}' is declared by both '{registered.GetType().FullName}' and '{leg.GetType().FullName}'; a key maps to exactly one leg type.");
			}

			byType.Add(declared.Type, leg);
		}
		return new LegRegistry(byType);
	}

	/// <summary>
	/// Each declared leg paired with the instance it names, one <see cref="ResolvedLeg"/> per entry in declaration order.
	/// A leg type resolves to its one registered instance, so a package declares each type at most once. Resolution is
	/// where a declaration and its instance are both known, so it hands the pairing forward rather than a bare instance
	/// list a consumer would have to re-correlate by position.
	/// </summary>
	/// <exception cref="LegTypeNotRegisteredException">A declared type has no registered implementation.</exception>
	/// <exception cref="DuplicateDeclaredLegException">Two entries declare the same type.</exception>
	public IReadOnlyList<ResolvedLeg> Resolve(IReadOnlyList<DeclaredLeg> declaredLegs)
	{
		Dictionary<string, string> idByType = new Dictionary<string, string>();
		List<ResolvedLeg> legs = new List<ResolvedLeg>(declaredLegs.Count);
		foreach (DeclaredLeg declared in declaredLegs)
		{
			if (!_byType.TryGetValue(declared.Type, out ILeg? leg))
			{
				throw new LegTypeNotRegisteredException(declared.Type);
			}

			if (idByType.TryGetValue(declared.Type, out string? resolvedId))
			{
				throw new DuplicateDeclaredLegException(declared.Type, resolvedId, declared.Id);
			}

			idByType.Add(declared.Type, declared.Id);
			legs.Add(new ResolvedLeg(declared, leg));
		}
		return legs;
	}
}

/// <summary>
/// The registered <see cref="ILeg"/> set cannot form a registry: two leg types share a <see cref="LegTypeAttribute"/>
/// key, or a registered type carries none. A registration bug surfaced loudly rather than masked by first-match
/// ordering (D-LC-9).
/// </summary>
sealed class LegRegistrationException : Exception
{
	public LegRegistrationException(string message) : base(message) { }
}

/// <summary>
/// A package declares a leg of a type no registered <see cref="ILeg"/> implements, so its flight plan cannot be
/// composed. Carries the declared <see cref="Type"/> so the caller names it (D-A-18).
/// </summary>
sealed class LegTypeNotRegisteredException : Exception
{
	public string Type { get; }

	public LegTypeNotRegisteredException(string type)
		: base($"No leg type is registered for '{type}'.") => Type = type;
}

/// <summary>
/// A package declares the same leg type more than once. A type resolves to its one registered instance, so a second
/// entry would run that instance twice and share its form section between both entries — surfaced with both entry ids
/// rather than silently aliased. The message is user-facing (D-A-18).
/// </summary>
sealed class DuplicateDeclaredLegException : Exception
{
	public DuplicateDeclaredLegException(string type, string firstId, string secondId)
		: base($"Legs '{firstId}' and '{secondId}' both declare the leg type '{type}'. A package declares each leg type at most once.")
	{
	}
}

# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /UnrealEngine.com/Temporary/Diagnostics }

# Module providing programmatic telemetry for Verse.
# Measurements are delivered natively to telemetry sinks when their transaction
# commits, and echoed to the Verse log as OTLP/JSON.

# Marker base class for telemetry channels. Subclass this (not log_channel
# directly) to declare a named telemetry instrument identifier. The Verse
# path of the subclass becomes the metric name in the analytics backend.
# Mirrors the log_channel-subclass-as-name pattern.
telemetry_channel<native><epic_internal> := class(log_channel){}

# Identifies the recording grain for a measurement.
# Kind is one of: 'player', 'global', 'session', 'team', 'guild',
# or a creator-defined kind string (e.g. 'squad', 'lobby', 'match').
# Id is the opaque identifier within the kind:
#   - For 'player': the anonymized_player_id (PPID).
#   - For 'global': empty string. The scope is the whole experience.
#   - For 'session': empty string. The session is implicit in the log.
#   - For 'team' / 'guild' / custom: the creator-supplied identifier.
telemetry_scope<native><epic_internal> := class<final><computes>:
    Kind<native><public>:string
    Id<native><public>:string

# Construct a player scope. Resolves the player's anonymized_player_id (PPID)
# via the Player Anonymized ID API. If PPID resolution is not yet available
# (e.g. login not complete), Id is set to 'ppid_unresolved' and a one-time
# warning is logged for that player — the call does not fail.
PlayerScope<native><epic_internal>(Player:player)<computes>:telemetry_scope

# Construct a global (experience-wide) scope.
GlobalScope<epic_internal>()<computes>:telemetry_scope =
    telemetry_scope{ Kind := "global", Id := "" }

# Construct a session scope. The session is implicit in the log entry's
# session context; Id is left empty.
SessionScope<epic_internal>()<computes>:telemetry_scope =
    telemetry_scope{ Kind := "session", Id := "" }

# Construct a team scope with the creator's team identifier.
TeamScope<epic_internal>(TeamId:string)<computes>:telemetry_scope =
    telemetry_scope{ Kind := "team", Id := TeamId }

# Construct a guild scope with the creator's guild identifier.
GuildScope<epic_internal>(GuildId:string)<computes>:telemetry_scope =
    telemetry_scope{ Kind := "guild", Id := GuildId }

# Construct a custom-grain scope with a creator-defined Kind tag and
# identifier. Use for grains not covered by the built-in factories
# (e.g. 'squad', 'lobby', 'match', 'tournament'). The native extractor
# passes the Kind tag through to OTLP unchanged.
CustomScope<epic_internal>(Kind:string, Id:string)<computes>:telemetry_scope =
    telemetry_scope{ Kind := Kind, Id := Id }

# Type tag preserving the original type of an attribute value across the
# on-wire serialization, so the analytics backend sees typed OTLP attributes
# rather than stringified values.
telemetry_attribute_kind<native><epic_internal> := enum<open>:
    StringKind
    IntKind
    FloatKind

# A single attribute (dimension) attached to a telemetry measurement.
# Construct via the MakeAttribute() factory overloads — do not construct directly.
# The factories are <transacts> so they can be called inside failure contexts,
# e.g. as an argument to telemetry_counter.Add[].
# Use attribute values from a small, fixed set, never unbounded ones such as
# unique IDs. Each counter, up/down counter and histogram keeps up to 2000
# distinct combinations of scope and attributes per session; measurements with
# a new combination after that are added together without their attributes.
telemetry_attribute<native><epic_internal> := class<final><unique>:
    Key<native><public>:string
    Value<native><public>:string
    Kind<native><public>:telemetry_attribute_kind

# Construct a string-valued attribute.
MakeAttribute<epic_internal>(Key:string, Value:string)<transacts>:telemetry_attribute =
    telemetry_attribute{ Key := Key, Value := Value, Kind := telemetry_attribute_kind.StringKind }

# Construct an int-valued attribute. Value is preserved as a JSON integer
# in the on-wire payload.
MakeAttribute<epic_internal>(Key:string, Value:int)<transacts>:telemetry_attribute =
    telemetry_attribute{ Key := Key, Value := ToString(Value), Kind := telemetry_attribute_kind.IntKind }

# Construct a float-valued attribute. Value is preserved as a JSON float
# (with decimal point) in the on-wire payload.
MakeAttribute<epic_internal>(Key:string, Value:float)<transacts>:telemetry_attribute =
    telemetry_attribute{ Key := Key, Value := ToString(Value), Kind := telemetry_attribute_kind.FloatKind }

# Monotonically increasing integer counter. Use for cumulative totals:
# events fired, items purchased, errors encountered. Each recording call
# emits one log line and returns synchronously.
# Construct via MakeTelemetryCounter().
telemetry_counter<native><epic_internal> := class<final><internal>:
    # The telemetry_channel subclass that names this instrument.
    Channel<native><public>:subtype(telemetry_channel)

    # Internal log used to emit lines. One log per instrument, constructed
    # once at instance creation — not per call.
    Logger<native><internal>:log

    # Increment by Delta for the given scope. Fails if Delta < 0.
    Add<public>(Scope:telemetry_scope, Delta:int, ?Attributes:[]telemetry_attribute = array{})<decides><computes>:void =
        Delta >= 0
        PrintIncrement(Scope, Delta, Attributes)

    # Increment by 1 for the given scope.
    Increment<public>(Scope:telemetry_scope, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        PrintIncrement(Scope, 1, Attributes)

    # Player-scope convenience for Add(PlayerScope(Player), Delta, Attributes).
    # Fails if Delta < 0.
    Add<public>(Player:player, Delta:int, ?Attributes:[]telemetry_attribute = array{})<decides><computes>:void =
        Add[PlayerScope(Player), Delta, ?Attributes := Attributes]

    # Player-scope convenience for Increment(PlayerScope(Player), Attributes).
    Increment<public>(Player:player, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        Increment(PlayerScope(Player), ?Attributes := Attributes)

    # Global-scope convenience for Add(GlobalScope(), Delta, Attributes).
    # Fails if Delta < 0.
    AddGlobal<public>(Delta:int, ?Attributes:[]telemetry_attribute = array{})<decides><computes>:void =
        Add[GlobalScope(), Delta, ?Attributes := Attributes]

    # Global-scope convenience for Increment(GlobalScope(), Attributes).
    IncrementGlobal<public>(?Attributes:[]telemetry_attribute = array{})<computes>:void =
        Increment(GlobalScope(), ?Attributes := Attributes)

    # Emits the log line for an increment. Callers are responsible for validating Delta.
    PrintIncrement<private>(Scope:telemetry_scope, Delta:int, Attributes:[]telemetry_attribute)<computes>:void =
        JsonString := Submit(Scope, Delta, ?Attributes := Attributes)
        # Echo of the submitted payload for developers. Telemetry sinks receive the measurement natively, not via the log.
        Logger.Print("TLM {JsonString}")

    # Submits the measurement to telemetry sinks when the enclosing transaction commits.
    # Returns its OTLP/JSON for the log echo.
    Submit<native><private>(Scope:telemetry_scope, Delta:int, ?Attributes:[]telemetry_attribute = array{})<computes>:string

# Construct a counter named by the given telemetry_channel subclass.
# Native so it can be <converges>, which lets a class field or module-scope constant be initialized with it.
MakeTelemetryCounter<native><epic_internal>(Channel:subtype(telemetry_channel))<converges>:telemetry_counter


# Counter that can increase or decrease. Use for current-state quantities:
# active players, items in inventory, concurrent connections.
# Construct via MakeTelemetryUpDownCounter().
telemetry_updown_counter<native><epic_internal> := class<final><internal>:
    # The telemetry_channel subclass that names this instrument.
    Channel<native><public>:subtype(telemetry_channel)

    # Internal log used to emit lines. One log per instrument, constructed
    # once at instance creation — not per call.
    Logger<native><internal>:log

    # Add Delta (may be negative) to the counter for the given scope.
    Add<public>(Scope:telemetry_scope, Delta:int, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        JsonString := Submit(Scope, Delta, ?Attributes := Attributes)
        # Echo of the submitted payload for developers. Telemetry sinks receive the measurement natively, not via the log.
        Logger.Print("TLM {JsonString}")

    # Player-scope convenience for Add(PlayerScope(Player), Delta, Attributes).
    Add<public>(Player:player, Delta:int, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        Add(PlayerScope(Player), Delta, ?Attributes := Attributes)

    # Global-scope convenience for Add(GlobalScope(), Delta, Attributes).
    AddGlobal<public>(Delta:int, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        Add(GlobalScope(), Delta, ?Attributes := Attributes)

    # Submits the measurement to telemetry sinks when the enclosing transaction commits.
    # Returns its OTLP/JSON for the log echo.
    Submit<native><private>(Scope:telemetry_scope, Delta:int, ?Attributes:[]telemetry_attribute = array{})<computes>:string

# Construct an up/down counter named by the given telemetry_channel subclass.
# Native so it can be <converges>, which lets a class field or module-scope constant be initialized with it.
MakeTelemetryUpDownCounter<native><epic_internal>(Channel:subtype(telemetry_channel))<converges>:telemetry_updown_counter


# Point-in-time measurement of an arbitrary numeric value. Use for values
# that are sampled rather than accumulated: current health, latency in
# milliseconds, frame rate, memory usage.
# Construct via MakeTelemetryGauge().
telemetry_gauge<native><epic_internal> := class<final><internal>:
    # The telemetry_channel subclass that names this instrument.
    Channel<native><public>:subtype(telemetry_channel)

    # Internal log used to emit lines. One log per instrument, constructed
    # once at instance creation — not per call.
    Logger<native><internal>:log

    # Record an instantaneous reading for the given scope.
    Record<public>(Scope:telemetry_scope, Value:float, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        JsonString := Submit(Scope, Value, ?Attributes := Attributes)
        # Echo of the submitted payload for developers. Telemetry sinks receive the measurement natively, not via the log.
        Logger.Print("TLM {JsonString}")

    # Player-scope convenience for Record(PlayerScope(Player), Value, Attributes).
    Record<public>(Player:player, Value:float, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        Record(PlayerScope(Player), Value, ?Attributes := Attributes)

    # Global-scope convenience for Record(GlobalScope(), Value, Attributes).
    RecordGlobal<public>(Value:float, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        Record(GlobalScope(), Value, ?Attributes := Attributes)

    # Submits the measurement to telemetry sinks when the enclosing transaction commits.
    # Returns its OTLP/JSON for the log echo.
    Submit<native><private>(Scope:telemetry_scope, Value:float, ?Attributes:[]telemetry_attribute = array{})<computes>:string

# Construct a gauge named by the given telemetry_channel subclass.
# Native so it can be <converges>, which lets a class field or module-scope constant be initialized with it.
MakeTelemetryGauge<native><epic_internal>(Channel:subtype(telemetry_channel))<converges>:telemetry_gauge


# Distribution of numeric samples. Use when you need percentiles, min, max,
# or mean — round-trip time, session length, score at level completion.
# Construct via MakeTelemetryHistogram().
telemetry_histogram<native><epic_internal> := class<final><internal>:
    # The telemetry_channel subclass that names this instrument.
    Channel<native><public>:subtype(telemetry_channel)

    # Internal log used to emit lines. One log per instrument, constructed
    # once at instance creation — not per call.
    Logger<native><internal>:log

    # Record one sample for the given scope.
    Record<public>(Scope:telemetry_scope, Value:float, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        JsonString := Submit(Scope, Value, ?Attributes := Attributes)
        # Echo of the submitted payload for developers. Telemetry sinks receive the measurement natively, not via the log.
        Logger.Print("TLM {JsonString}")

    # Player-scope convenience for Record(PlayerScope(Player), Value, Attributes).
    Record<public>(Player:player, Value:float, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        Record(PlayerScope(Player), Value, ?Attributes := Attributes)

    # Global-scope convenience for Record(GlobalScope(), Value, Attributes).
    RecordGlobal<public>(Value:float, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        Record(GlobalScope(), Value, ?Attributes := Attributes)

    # Submits the measurement to telemetry sinks when the enclosing transaction commits.
    # Returns its OTLP/JSON for the log echo.
    Submit<native><private>(Scope:telemetry_scope, Value:float, ?Attributes:[]telemetry_attribute = array{})<computes>:string

# Construct a histogram named by the given telemetry_channel subclass.
# Native so it can be <converges>, which lets a class field or module-scope constant be initialized with it.
MakeTelemetryHistogram<native><epic_internal>(Channel:subtype(telemetry_channel))<converges>:telemetry_histogram


# Discrete, named occurrence with an optional attribute payload. Use for
# things that happen at a point in time with structured context: level
# started, offer accepted, player eliminated.
# Note: the name telemetry_event matches the OTel-canonical Event
# instrument. It is unrelated to Verse listenable events (e.g. _event-
# suffixed members on devices).
# Construct via MakeTelemetryEvent().
telemetry_event<native><epic_internal> := class<final><internal>:
    # The telemetry_channel subclass that names this instrument.
    Channel<native><public>:subtype(telemetry_channel)

    # Internal log used to emit lines. One log per instrument, constructed
    # once at instance creation — not per call. Native so that Submit can
    # report the log level as the event's severity.
    Logger<native><internal>:log

    # Emit one event instance for the given scope.
    Emit<public>(Scope:telemetry_scope, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        JsonString := Submit(Scope, ?Attributes := Attributes)
        # Echo of the submitted payload for developers. Telemetry sinks receive the measurement natively, not via the log.
        Logger.Print("TLM {JsonString}")

    # Player-scope convenience for Emit(PlayerScope(Player), Attributes).
    Emit<public>(Player:player, ?Attributes:[]telemetry_attribute = array{})<computes>:void =
        Emit(PlayerScope(Player), ?Attributes := Attributes)

    # Global-scope convenience for Emit(GlobalScope(), Attributes).
    EmitGlobal<public>(?Attributes:[]telemetry_attribute = array{})<computes>:void =
        Emit(GlobalScope(), ?Attributes := Attributes)

    # Submits the measurement to telemetry sinks when the enclosing transaction commits.
    # Returns its OTLP/JSON for the log echo.
    Submit<native><private>(Scope:telemetry_scope, ?Attributes:[]telemetry_attribute = array{})<computes>:string

# Construct an event named by the given telemetry_channel subclass.
# Native so it can be <converges>, which lets a class field or module-scope constant be initialized with it.
MakeTelemetryEvent<native><epic_internal>(Channel:subtype(telemetry_channel))<converges>:telemetry_event

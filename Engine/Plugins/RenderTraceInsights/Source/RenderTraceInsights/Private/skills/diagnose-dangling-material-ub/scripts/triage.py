#!/usr/bin/env python3
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
"""Gathers the evidence for one stale uniform buffer pointer from a database written by RenderTrace.ExportMaterialCacheTrace.

Usage:
    triage.py <db> <address> [--json] [--max-holders N] [--frames N] [--no-sweep] [--buffer-id N]

The address may be written with or without 0x. The latest buffer instance at the address is analyzed, because traces end at the
crash; --buffer-id selects another instance (e.g. a stale buffer found by the safety net, whose address was reused later). The output lists facts with their database IDs and, for every consumer still holding the buffer, the classification rule it
matched. Consumers released only by the editor's stale Nanite bin rebuild (r.Nanite.MaterialBins.RefreshStaleMaterialUB) count as
holders too: the safety net rescued them, but the refresh that should have released them didn't happen. It also reports when engine activity in the trace ends, what the scene did after the release, the scene activity of the
holders' owners, and (unless --no-sweep) every other consumer still holding a destroyed buffer at the end of the trace. It
deliberately doesn't draw conclusions beyond the rules: verify them with query.py and reason about the cause yourself.
"""

import argparse
import collections
import json
import os
import sqlite3
import sys

SUPPORTED_SCHEMA_VERSION = '5'

# FMaterialUpdateContext::EOptions.
UPDATE_OPTION_FLAGS = (
    (0x01, 'ReregisterComponents'),
    (0x02, 'SyncWithRenderingThread'),
    (0x04, 'RecreateRenderStates'),
    (0x08, 'SkipRecacheStaticPermutations'),
    (0x10, 'SkipUpdateStaticDrawLists'),
)


def parse_address(text):
    """Returns the address the way the database stores it: the exporter writes pointers as signed 64-bit integers, so an address with
    bit 63 set (e.g. a tagged pointer) is stored as a negative number."""
    cleaned = text.strip().strip('`\'"').replace(' ', '').replace('_', '').replace("'", '')
    if cleaned.lower().startswith('0x'):
        cleaned = cleaned[2:]
    value = int(cleaned, 16)
    if value < 0 or value >= 1 << 64:
        raise ValueError(f'address out of range: {text}')
    return value - (1 << 64) if value >= 1 << 63 else value


def hex_address(value):
    # Stored addresses are signed; print them as the 16-digit unsigned form used by the v_* views and engine logs.
    return None if value is None else f'{value & 0xFFFFFFFFFFFFFFFF:016X}'


def decode_options(options):
    if options is None:
        return None
    names = [name for flag, name in UPDATE_OPTION_FLAGS if options & flag]
    unknown = options & ~sum(flag for flag, _ in UPDATE_OPTION_FLAGS)
    if unknown:
        names.append(f'0x{unknown:X}')
    return ' | '.join(names) if names else 'none'


def scene_phase(kind, index, count):
    """Scene updates enqueued inside an update context. In a context which recreates render states the first is the teardown and the
    last the recreation; other contexts only have unrelated scene updates enqueued while they were active."""
    if kind != 'recreate':
        return 'inside the update'
    if count == 1:
        return 'teardown or rebuild'
    if index == 0:
        return 'teardown'
    return 'rebuild' if index == count - 1 else 'intermediate'


def update_kind(update):
    """How the releasing update was supposed to refresh the buffer's consumers.

    shader_compile: dirtied components are recreated later. recreate: every registered component's render state is torn down before
    the release and rebuilt after it. static: the selected primitives' cached draw commands and Nanite bins are rebuilt in place.
    none: no refresh. open: the update context never ended in the trace. unknown: the update began before the trace."""
    if update is None or not update.get('traced'):
        return None
    if not update['begin_observed']:
        return 'unknown'
    if update['source'] != 'UpdateContext':
        return 'shader_compile'
    if update['end_time'] is None:
        return 'open'
    return {'RecreateRenderStates': 'recreate', 'ReregisterComponents': 'recreate', 'StaticDrawLists': 'static'}.get(update['refresh_mode'], 'none')


def teardown_of(update):
    scene_updates = update.get('scene_updates') if update else None
    return scene_updates[0] if scene_updates else None


class Database:
    def __init__(self, path):
        # The plain path is used rather than a file URI, which would misread network paths and special characters. connect() would create
        # a missing file, so the file is checked first, and query_only blocks writes.
        if not os.path.isfile(path):
            raise FileNotFoundError(f'no database file at {path}')
        self.connection = sqlite3.connect(path)
        self.connection.execute('PRAGMA query_only = ON')
        self.connection.row_factory = sqlite3.Row
        self.event_types = {row['name']: row['type'] for row in self.rows('SELECT type, name FROM event_types')}
        self.meta = {row['key']: row['value'] for row in self.rows('SELECT key, value FROM meta')}
        self.primitive_cache = {}

    def rows(self, sql, *args):
        return [dict(row) for row in self.connection.execute(sql, args)]

    def row(self, sql, *args):
        result = self.connection.execute(sql, args).fetchone()
        return dict(result) if result is not None else None

    def event(self, event_id):
        if event_id is None:
            return None
        return self.row('''
            SELECT e.*, et.name AS type_name, t.name AS thread_name
            FROM events e JOIN event_types et ON et.type = e.type LEFT JOIN threads t ON t.thread_id = e.thread_id
            WHERE e.event_id = ?''', event_id)

    def proxy(self, proxy_id):
        if proxy_id is None:
            return None
        return self.row('''
            SELECT p.*, s.text AS name FROM material_proxies p LEFT JOIN strings s ON s.string_id = p.name_id WHERE p.proxy_id = ?''', proxy_id)

    def buffer(self, buffer_id):
        if buffer_id is None:
            return None
        return self.row('SELECT * FROM uniform_buffers WHERE uniform_buffer_id = ?', buffer_id)

    def primitive(self, primitive_id):
        if primitive_id is None:
            return None
        if primitive_id not in self.primitive_cache:
            self.primitive_cache[primitive_id] = self.row('''
                SELECT psi.*, o.text AS owner_name, r.text AS resource_name
                FROM primitive_scene_infos psi LEFT JOIN strings o ON o.string_id = psi.owner_name_id
                    LEFT JOIN strings r ON r.string_id = psi.resource_name_id
                WHERE psi.primitive_id = ?''', primitive_id)
        return self.primitive_cache[primitive_id]

    def callstack(self, callstack_id, max_frames):
        if callstack_id is None:
            return []
        return self.rows('''
            SELECT frame_index, address_hex, module, symbol, file, line, status FROM v_callstacks
            WHERE callstack_id = ? ORDER BY frame_index LIMIT ?''', callstack_id, max_frames)


def describe_buffer(db, buffer):
    proxy = db.proxy(buffer['owner_proxy_id'])
    return {
        'uniform_buffer_id': buffer['uniform_buffer_id'],
        'address': hex_address(buffer['address']),
        'create_time': buffer['create_time'],
        'create_observed': bool(buffer['create_observed']),
        'destroy_time': buffer['destroy_time'],
        'destroy_observed': bool(buffer['destroy_observed']),
        'owner_proxy_id': buffer['owner_proxy_id'],
        'owner_proxy_name': proxy['name'] if proxy else None,
    }


def find_replacement(db, release, buffer_id):
    """The buffer the owner proxy uses after the release: the new buffer of a replacing evaluation, or the buffer assigned by the
    first evaluation after an invalidation."""
    evaluated = db.event_types['ExpressionsEvaluated']
    if release['type'] == evaluated:
        return release['uniform_buffer_vs_id'] if release['previous_uniform_buffer_vs_id'] == buffer_id else release['uniform_buffer_id']

    sql = 'SELECT * FROM events WHERE type = ? AND proxy_id = ? AND event_id > ?'
    args = [evaluated, release['proxy_id'], release['event_id']]
    if release['feature_level'] is not None:
        sql += ' AND feature_level = ?'
        args.append(release['feature_level'])
    evaluation = db.row(sql + ' ORDER BY event_id LIMIT 1', *args)
    if evaluation is None:
        return None
    return evaluation['uniform_buffer_vs_id'] if release['is_vs'] else evaluation['uniform_buffer_id']


def gather_update(db, update_id, proxy, max_listed):
    update = db.row('SELECT * FROM v_material_updates WHERE update_id = ?', update_id)
    if update is None:
        return {'update_id': update_id, 'traced': False}

    # Addresses are formatted with hex_address() rather than SQL printf(), which turns NULL into a zero address.
    materials = db.rows('''
        SELECT um.time, um.material_interface_address, s.text AS name
        FROM update_materials um LEFT JOIN strings s ON s.string_id = um.name_id WHERE um.update_id = ? ORDER BY um.time''', update_id)
    for material in materials:
        material['material_interface_address'] = hex_address(material['material_interface_address'])
    instances = db.rows('''
        SELECT time, instance_address, parent_address, render_proxy_address, proxy_id, name, has_static_permutation_resource
        FROM v_update_instances WHERE update_id = ? ORDER BY time''', update_id)
    for instance in instances:
        for key in ('instance_address', 'parent_address', 'render_proxy_address'):
            instance[key] = hex_address(instance[key])
    scene_updates = db.rows('''
        SELECT scene_update_id, num_scenes, enqueue_time, execute_time FROM update_scene_updates WHERE update_id = ? ORDER BY enqueue_time''', update_id)

    def count(sql):
        return db.row(sql, update_id)['n']

    is_context = update['source_name'] == 'UpdateContext'
    result = {
        'update_id': update_id,
        'traced': True,
        'source': update['source_name'],
        'options': decode_options(update['options']) if is_context else None,
        'refresh_mode': update['refresh_mode_name'],
        'processed': None if update['processed'] is None else bool(update['processed']),
        'begin_time': update['begin_time'],
        'begin_observed': bool(update['begin_observed']),
        'end_time': update['end_time'],
        'shader_maps_applied_time': update['shader_maps_applied_time'],
        'static_meshes_queued_time': update['static_meshes_queued_time'],
        'num_static_mesh_primitives': update['num_static_mesh_primitives'],
        'callstack_id': update['callstack_id'],
        'num_materials': len(materials),
        'num_dirtied_components': count('SELECT COUNT(*) AS n FROM update_components WHERE update_id = ?'),
        'num_selected_components': count('SELECT COUNT(*) AS n FROM update_static_mesh_components WHERE update_id = ?'),
        'num_recached_instances': len(instances),
        'num_scene_updates': len(scene_updates),
        'num_invalidated_proxy_events': db.row('SELECT COUNT(*) AS n FROM events WHERE update_id = ? AND type = ?', update_id, db.event_types['CacheInvalidated'])['n'],
        'num_released_buffers': db.row('SELECT COUNT(*) AS n FROM events WHERE update_id = ? AND type = ?', update_id, db.event_types['UniformBufferReleased'])['n'],
        'materials': materials[:max_listed],
        'recached_instances': instances[:max_listed],
        'scene_updates': scene_updates,
    }
    result['kind'] = update_kind(result)
    for index, scene_update in enumerate(scene_updates):
        scene_update['phase'] = scene_phase(result['kind'], index, len(scene_updates))

    if is_context:
        # Update contexts report the render proxy of every instance they recache, which links the owner proxy to its instance.
        recached = [instance for instance in instances if proxy and instance['proxy_id'] == proxy['proxy_id']]
        result['owner_proxy_recached_as_instance'] = recached[0]['name'] if recached else None
    elif proxy and proxy['name']:
        # Proxy names come from the material's name, update materials from the UObject's full name, so a substring match is the best
        # available association. It's a hint, not proof.
        result['owner_proxy_name_matches_an_update_material'] = any(
            material['name'] and proxy['name'].lower() in material['name'].lower() for material in materials)
    return result


def gather_consumers(db, buffer_id):
    return db.rows('''
        SELECT c.consumer_id, c.register_event_id, c.release_event_id, et.name AS kind, reg.time AS acquire_time, reg.primitive_id,
            reg.proxy_id, reg.serial_number AS captured_serial_number, reg.proxy_serial_number AS proxy_serial_at_acquire,
            reg.bin_id, reg.bin_index, mp.name AS mesh_pass, reg.num_commands, rel.time AS release_time,
            s.stale_bin_scan_id AS rescued_by_stale_bin_scan_id, s.time AS rescue_scan_time
        FROM events reg JOIN consumers c ON c.register_event_id = reg.event_id JOIN event_types et ON et.type = reg.type
            LEFT JOIN events rel ON rel.event_id = c.release_event_id LEFT JOIN mesh_passes mp ON mp.mesh_pass = reg.mesh_pass
            LEFT JOIN nanite_stale_bin_scans s ON s.stale_bin_scan_id = rel.stale_bin_scan_id AND {RESCUED_CONDITION}
        WHERE reg.uniform_buffer_id = ? ORDER BY reg.event_id'''.format(RESCUED_CONDITION=RESCUED_CONDITION), buffer_id)


# A consumer released by the stale bin rebuild (rel) was rescued if its buffer is one the scan found stale. The rebuild also releases the
# marked primitives' other, up to date bins, which weren't at risk.
RESCUED_CONDITION = '''EXISTS (SELECT 1 FROM events sb JOIN event_types st ON st.type = sb.type AND st.name = 'NaniteStaleBinFound'
    WHERE sb.stale_bin_scan_id = rel.stale_bin_scan_id AND sb.uniform_buffer_id = reg.uniform_buffer_id)'''


def is_holder(consumer):
    """The trace ends at the crash, so the consumers which never released the buffer are the ones which can still use it. The ones the
    stale bin rebuild released would have held it too without the safety net."""
    return consumer['release_event_id'] is None or consumer['rescued_by_stale_bin_scan_id'] is not None


def gather_holder(db, consumer, buffer, release, update):
    update_id = update['update_id'] if update else None
    kind = update.get('kind') if update else None
    primitive = db.primitive(consumer['primitive_id'])
    holder = dict(consumer)
    holder['primitive'] = None
    holder['dirtied_by_releasing_update'] = None
    holder['dirtied_by_releasing_update_other_proxy'] = []
    holder['dirtied_by_any_update'] = []
    holder['selected_by_releasing_update'] = None
    holder['in_scene_at_teardown'] = None
    holder['later_scene_info'] = None

    if primitive is not None:
        holder['primitive'] = {
            'primitive_id': primitive['primitive_id'],
            'scene_info_address': hex_address(primitive['address']),
            'scene_proxy_address': hex_address(primitive['scene_proxy_address']),
            'scene_address': hex_address(primitive['scene_address']),
            'primitive_component_id': primitive['primitive_component_id'],
            'owner_name': primitive['owner_name'],
            'resource_name': primitive['resource_name'],
            'is_nanite': bool(primitive['is_nanite']),
            'add_time': primitive['add_time'],
            'add_observed': bool(primitive['add_observed']),
            'remove_time': primitive['remove_time'],
        }

        component_id = primitive['primitive_component_id']
        scene_proxy = primitive['scene_proxy_address']
        if component_id is not None:
            if update_id is not None:
                matches = db.rows('''
                    SELECT uc.component_id, uc.time, uc.scene_proxy_address, uc.component_object_address, s.text AS name
                    FROM update_components uc LEFT JOIN strings s ON s.string_id = uc.name_id
                    WHERE uc.update_id = ? AND uc.primitive_component_id = ?''', update_id, component_id)
                for match in matches:
                    used_materials = db.rows('''
                        SELECT m.material_interface_address, s.text AS name
                        FROM update_component_materials m LEFT JOIN strings s ON s.string_id = m.name_id WHERE m.component_id = ?''', match['component_id'])
                    for used_material in used_materials:
                        used_material['material_interface_address'] = hex_address(used_material['material_interface_address'])
                    entry = {
                        'component_row_id': match['component_id'],
                        'time': match['time'],
                        'name': match['name'],
                        'scene_proxy_address': hex_address(match['scene_proxy_address']),
                        'component_object_address': hex_address(match['component_object_address']),
                        'used_materials': used_materials,
                    }
                    if match['scene_proxy_address'] == scene_proxy:
                        holder['dirtied_by_releasing_update'] = entry
                    else:
                        holder['dirtied_by_releasing_update_other_proxy'].append(entry)

            if scene_proxy is not None:
                holder['dirtied_by_any_update'] = db.rows('''
                    SELECT update_id, time FROM update_components WHERE primitive_component_id = ? AND scene_proxy_address = ? ORDER BY time''',
                    component_id, scene_proxy)

            if kind == 'static':
                holder['selected_by_releasing_update'] = db.row('''
                    SELECT component_id AS component_row_id, time, name, scene_proxy_address_hex AS scene_proxy_address,
                        primitive_scene_info_address_hex AS scene_info_address
                    FROM v_update_static_mesh_components WHERE update_id = ? AND primitive_component_id = ? AND scene_proxy_address = ?''',
                    update_id, component_id, scene_proxy)

            later = db.row('''
                SELECT primitive_id, scene_proxy_address, scene_address, add_time, remove_time FROM primitive_scene_infos
                WHERE primitive_component_id = ? AND primitive_id > ? ORDER BY primitive_id LIMIT 1''', component_id, primitive['primitive_id'])
            if later is not None:
                captured = db.row('''
                    SELECT reg.uniform_buffer_id, reg.serial_number, reg.time, b.address
                    FROM events reg JOIN consumers c ON c.register_event_id = reg.event_id LEFT JOIN uniform_buffers b ON b.uniform_buffer_id = reg.uniform_buffer_id
                    WHERE reg.primitive_id = ? AND reg.proxy_id = ? ORDER BY reg.event_id LIMIT 1''', later['primitive_id'], consumer['proxy_id'])
                if captured is not None:
                    captured['address'] = hex_address(captured['address'])
                holder['later_scene_info'] = {
                    'primitive_id': later['primitive_id'],
                    'scene_proxy_address': hex_address(later['scene_proxy_address']),
                    'scene_address': hex_address(later['scene_address']),
                    'add_time': later['add_time'],
                    'remove_time': later['remove_time'],
                    'first_capture_of_same_material_proxy': captured,
                }

        # A recreate context tears down every component it selects before releasing the buffers, so a scene info that was in the scene
        # when the teardown executed and stayed there wasn't selected.
        teardown = teardown_of(update) if kind == 'recreate' else None
        if teardown is not None and teardown['execute_time'] is not None:
            # Without a traced addition, add_time is only the first time the scene info was seen; it was added before the trace started.
            added_before_teardown = not primitive['add_observed'] or primitive['add_time'] < teardown['execute_time']
            holder['in_scene_at_teardown'] = added_before_teardown and (
                primitive['remove_time'] is None or primitive['remove_time'] > teardown['execute_time'])

    holder['rule'], holder['rule_reason'] = classify(holder, buffer, release, update)
    return holder


def classify(holder, buffer, release, update):
    primitive = holder['primitive']
    if release is None:
        return 'buffer-not-released', 'the owner never released this buffer in the trace; check how it was destroyed'
    if holder['acquire_time'] > release['time']:
        return 'registered-after-release', 'the consumer captured the buffer after its owner had already released it'
    if primitive is None:
        return 'unclassified', 'no scene info record for the consumer'
    # A removal after a rescue would have released the registration then; the refresh the rules look for should have happened before.
    rescued_before_removal = holder['rescued_by_stale_bin_scan_id'] is not None and (
        primitive['remove_time'] is None or primitive['remove_time'] >= holder['release_time'])
    if primitive['remove_time'] is not None and not rescued_before_removal:
        return 'removed-not-released', 'the scene info was removed from the scene but this registration was never released'

    # Past this point the scene info was either never removed, or removed only after the safety net rescued the registration.
    if primitive['remove_time'] is None:
        not_removed = 'it was never removed from the scene'
    else:
        not_removed = (f"it was not removed from the scene before the safety net rebuilt its Nanite bins at {holder['release_time']:.6f} "
                       f"(it was removed later, at {primitive['remove_time']:.6f})")
    if update is None:
        return 'no-traced-update', 'the release is not attributed to a traced material update, so there is no refresh to check'

    kind = update.get('kind')
    if kind is None:
        return 'unclassified', 'the releasing update has no record in the trace'
    if kind == 'unknown':
        return 'unclassified', 'the releasing update began before the trace, so how it refreshed the consumers is unknown'
    if kind == 'open':
        return 'unclassified', 'the releasing update context was still open at the end of the trace, so its refresh may not have happened yet'
    if kind == 'none':
        return 'not-refreshed-by-update', 'the releasing update context refreshed no consumers (neither recreated render states nor rebuilt static draw lists)'

    if kind == 'recreate':
        teardown = teardown_of(update)
        if teardown is None or teardown['execute_time'] is None:
            return 'unclassified', 'the releasing update context recreates render states, but no teardown scene update was traced for it'
        if not holder['in_scene_at_teardown']:
            return 'unclassified', 'the scene info was added after the releasing update context tore down the render states'
        return 'skipped-by-recreate-context', f'the scene info was in the scene when the releasing update context tore down the render states and {not_removed}, so the context did not select it'

    if primitive['primitive_component_id'] is None:
        return 'unclassified', 'the scene info was added before tracing started, so its PrimitiveId is unknown'

    if kind == 'static':
        if holder['selected_by_releasing_update'] is not None:
            return 'selected-not-recached', 'the releasing update context selected this primitive for an in-place rebuild of its cached draw commands and Nanite bins, but this registration was never released'
        return 'not-selected', 'the releasing update context rebuilt static draw lists but did not select this primitive (no match on PrimitiveId and scene proxy)'

    if holder['dirtied_by_releasing_update'] is not None:
        return 'dirtied-not-recreated', f'the releasing update dirtied this primitive (same PrimitiveId and scene proxy) but {not_removed}'
    return 'not-dirtied', f'the releasing update did not dirty this primitive (no match on PrimitiveId and scene proxy) and {not_removed}'


def gather_activity(db, buffer):
    """When engine activity ends. The trace can run long after the crash (e.g. while the crash handler runs), so trace_duration
    isn't the crash time; the last scene and consumer events are a much better estimate."""
    types = db.event_types

    def last_event(*names):
        placeholders = ', '.join('?' for _ in names)
        return db.row(f'SELECT MAX(time) AS t FROM events WHERE type IN ({placeholders})', *[types[name] for name in names])['t']

    activity = {
        'trace_duration': float(db.meta['trace_duration']) if db.meta.get('trace_duration') else None,
        'last_consumer_registration': last_event('NaniteBinRegistered', 'MeshDrawCommandsCached'),
        'last_consumer_release': last_event('NaniteBinUnregistered', 'MeshDrawCommandsRemoved'),
        'last_scene_add': db.row('SELECT MAX(add_time) AS t FROM primitive_scene_infos WHERE add_observed = 1')['t'],
        'last_scene_remove': db.row('SELECT MAX(remove_time) AS t FROM primitive_scene_infos')['t'],
        'last_material_event': last_event('CacheInvalidated', 'UniformBufferReleased', 'ExpressionsEvaluated'),
    }
    times = [value for key, value in activity.items() if key != 'trace_duration' and value is not None]
    activity['activity_end'] = max(times) if times else None
    if activity['activity_end'] is not None and buffer['destroy_time'] is not None:
        activity['buffer_destroy_to_activity_end'] = activity['activity_end'] - buffer['destroy_time']
    return activity


def gather_context_followup(consumers, release, update):
    """Update contexts refresh the consumers at known points: a recreate context tears down the render states before releasing the
    buffers and rebuilds them after, and the static path marks the selected primitives right after the releases, so that the next scene
    update removes and rebuilds their registrations."""
    release_times = [c['release_time'] for c in consumers if c['release_time'] is not None and not is_holder(c)]
    followup = {'kind': update['kind'], 'update_begin': update['begin_time'], 'update_end': update['end_time']}

    if update['kind'] == 'recreate':
        teardown = teardown_of(update)
        rebuild = update['scene_updates'][-1] if len(update['scene_updates']) > 1 else None
        teardown_time = teardown['execute_time'] if teardown else None
        followup.update({
            'num_scene_updates': len(update['scene_updates']),
            'teardown_executed': teardown_time,
            'rebuild_executed': rebuild['execute_time'] if rebuild else None,
            'buffer_release': release['time'],
        })
        if teardown_time is not None:
            followup['consumers_released_by_teardown'] = sum(1 for t in release_times if update['begin_time'] <= t <= teardown_time)
            followup['consumers_released_after_teardown'] = sum(1 for t in release_times if t > teardown_time)
    else:
        queued = update['static_meshes_queued_time']
        followup.update({
            'buffer_release': release['time'],
            'static_meshes_queued': queued,
            'num_selected_components': update['num_selected_components'],
            'num_static_mesh_primitives': update['num_static_mesh_primitives'],
        })
        if queued is not None:
            followup['consumers_released_before_queue'] = sum(1 for t in release_times if release['time'] < t <= queued)
            followup['consumers_released_after_queue'] = sum(1 for t in release_times if t > queued)
    return followup


def gather_release_followup(db, consumers, release, update):
    """The scene update which released the buffer's other consumers (its peers). A scene update removes primitives before adding
    the new ones, so the first addition after the peer releases ends that update's removal phase: a holder which wasn't removed by
    then wasn't part of that update. Removals after the additions started belong to a later update."""
    if release is None:
        return None
    if update is not None and update.get('kind') in ('recreate', 'static'):
        return gather_context_followup(consumers, release, update)

    peer_times = sorted(c['release_time'] for c in consumers if c['release_time'] is not None and not is_holder(c) and c['release_time'] > release['time'])
    followup = {'kind': update.get('kind') if update else None, 'peers_released_after_buffer_release': len(peer_times)}
    if not peer_times:
        return followup

    types = db.event_types
    first_add = db.row('SELECT MIN(add_time) AS t FROM primitive_scene_infos WHERE add_observed = 1 AND add_time > ?', peer_times[0])['t']
    followup.update({
        'first_peer_release': peer_times[0],
        'last_peer_release': peer_times[-1],
        'scene_removes_from_release_to_first_add': db.row('''
            SELECT COUNT(*) AS n FROM primitive_scene_infos WHERE remove_time > ? AND (? IS NULL OR remove_time <= ?)''',
            release['time'], first_add, first_add)['n'],
        'first_scene_add_after_peer_releases': first_add,
    })
    if first_add is not None:
        followup['from_first_add_to_end_of_trace'] = {
            'scene_adds': db.row('SELECT COUNT(*) AS n FROM primitive_scene_infos WHERE add_observed = 1 AND add_time >= ?', first_add)['n'],
            'scene_removes': db.row('SELECT COUNT(*) AS n FROM primitive_scene_infos WHERE remove_time > ?', first_add)['n'],
            'consumer_registrations': db.row('SELECT COUNT(*) AS n FROM events WHERE type IN (?, ?) AND time >= ?',
                types['NaniteBinRegistered'], types['MeshDrawCommandsCached'], first_add)['n'],
            'consumer_releases': db.row('SELECT COUNT(*) AS n FROM events WHERE type IN (?, ?) AND time > ?',
                types['NaniteBinUnregistered'], types['MeshDrawCommandsRemoved'], first_add)['n'],
        }
    return followup


def gather_owner_activity(db, holders, since, max_owners=5):
    """Scene activity of the holders' owners after the release. A removal followed by an addition of the same PrimitiveId is a
    render state recreate; a removal without a later addition is the component leaving the scene (unregistered, streamed out) or
    the trace ending first."""
    if since is None:
        return []
    owners = collections.Counter()
    for holder in holders:
        primitive = db.primitive(holder['primitive_id'])
        if primitive is not None and primitive['owner_name_id'] is not None:
            owners[(primitive['owner_name_id'], primitive['owner_name'])] += 1

    result = []
    for (owner_name_id, owner_name), num_holders in owners.most_common(max_owners):
        removed = db.row('''
            SELECT COUNT(*) AS removed,
                SUM(CASE WHEN EXISTS (SELECT 1 FROM primitive_scene_infos n WHERE n.primitive_component_id = p.primitive_component_id
                    AND n.primitive_id > p.primitive_id) THEN 1 ELSE 0 END) AS readded
            FROM primitive_scene_infos p WHERE p.owner_name_id = ? AND p.remove_time > ?''', owner_name_id, since)
        result.append({
            'owner_name': owner_name,
            'num_holders': num_holders,
            'scene_infos_removed_after_release': removed['removed'],
            'of_which_readded_later': removed['readded'] or 0,
            'scene_infos_added_after_release': db.row('''
                SELECT COUNT(*) AS n FROM primitive_scene_infos WHERE owner_name_id = ? AND add_observed = 1 AND add_time > ?''', owner_name_id, since)['n'],
            'scene_infos_in_scene_at_end': db.row('SELECT COUNT(*) AS n FROM primitive_scene_infos WHERE owner_name_id = ? AND remove_time IS NULL', owner_name_id)['n'],
        })
    return result


def gather_sweep(db, buffer_id, max_listed):
    """Every consumer that still held a destroyed buffer at the end of the trace, or was only released by the stale bin rebuild, not just
    the holders of this address."""
    rows = db.rows('''
        SELECT c.consumer_id, reg.primitive_id, reg.uniform_buffer_id, b.address, b.destroy_time, r.update_id, o.text AS owner_name,
            ps.text AS owner_proxy_name, rel.stale_bin_scan_id IS NOT NULL AND {RESCUED_CONDITION} AS rescued
        FROM consumers c JOIN events reg ON reg.event_id = c.register_event_id
            JOIN uniform_buffers b ON b.uniform_buffer_id = reg.uniform_buffer_id
            LEFT JOIN events rel ON rel.event_id = c.release_event_id
            LEFT JOIN events r ON r.event_id = b.release_event_id
            LEFT JOIN primitive_scene_infos psi ON psi.primitive_id = reg.primitive_id
            LEFT JOIN strings o ON o.string_id = psi.owner_name_id
            LEFT JOIN material_proxies p ON p.proxy_id = b.owner_proxy_id
            LEFT JOIN strings ps ON ps.string_id = p.name_id
        WHERE (c.release_event_id IS NULL AND b.destroy_time IS NOT NULL) OR (rel.stale_bin_scan_id IS NOT NULL AND {RESCUED_CONDITION})'''.format(
            RESCUED_CONDITION=RESCUED_CONDITION))

    update_labels = {}
    for update in db.rows('SELECT update_id, begin_observed, source_name, refresh_mode_name, end_time FROM v_material_updates'):
        if not update['begin_observed']:
            label = 'began before the trace'
        elif update['source_name'] != 'UpdateContext':
            label = update['source_name']
        else:
            label = f"{update['source_name']}, {update['refresh_mode_name'] if update['end_time'] is not None else 'not ended'}"
        update_labels[update['update_id']] = f"{update['update_id']} ({label})"

    buffers = {}
    for row in rows:
        entry = buffers.setdefault(row['uniform_buffer_id'], {
            'uniform_buffer_id': row['uniform_buffer_id'],
            'address': hex_address(row['address']),
            'owner_proxy_name': row['owner_proxy_name'],
            'destroy_time': row['destroy_time'],
            'releasing_update_id': update_labels.get(row['update_id'], row['update_id']),
            'holders': 0,
            'rescued_holders': 0,
            'is_analyzed_buffer': row['uniform_buffer_id'] == buffer_id,
        })
        entry['holders'] += 1
        entry['rescued_holders'] += 1 if row['rescued'] else 0

    return {
        'num_consumers': len(rows),
        'num_rescued_by_stale_bin_rebuild': sum(1 for row in rows if row['rescued']),
        'num_primitives': len({row['primitive_id'] for row in rows}),
        'num_buffers': len(buffers),
        'by_owner_name': collections.Counter(row['owner_name'] for row in rows).most_common(),
        'by_releasing_update': collections.Counter(update_labels.get(row['update_id'], row['update_id']) for row in rows).most_common(),
        'buffers': sorted(buffers.values(), key=lambda b: -b['holders'])[:max_listed],
    }


def summarize_consumers(consumers, buffer, release):
    release_time = release['time'] if release else None
    destroy_time = buffer['destroy_time']
    counts = collections.Counter()
    for consumer in consumers:
        if consumer['release_event_id'] is None:
            counts['never_released'] += 1
        elif consumer['rescued_by_stale_bin_scan_id'] is not None:
            counts['released_by_stale_bin_rebuild'] += 1
        elif release_time is None:
            # The owner's release wasn't traced, so the only reference point is the buffer's destruction, if that was traced at all.
            if destroy_time is None:
                counts['released_no_traced_release_or_destroy'] += 1
            elif consumer['release_time'] <= destroy_time:
                counts['released_before_buffer_destroy_no_traced_release'] += 1
            else:
                counts['released_after_buffer_destroy'] += 1
        elif consumer['release_time'] <= release_time:
            counts['released_before_buffer_release'] += 1
        elif destroy_time is None or consumer['release_time'] <= destroy_time:
            counts['released_between_buffer_release_and_destroy'] += 1
        else:
            counts['released_after_buffer_destroy'] += 1
    counts['total'] = len(consumers)
    return dict(counts)


def group_holders(holders):
    def count(key):
        return collections.Counter(key(holder) for holder in holders).most_common()

    return {
        'by_rule': count(lambda h: h['rule']),
        'by_kind': count(lambda h: h['kind']),
        'by_owner_name': count(lambda h: h['primitive']['owner_name'] if h['primitive'] else None),
        'by_resource_name': count(lambda h: h['primitive']['resource_name'] if h['primitive'] else None),
        'by_scene': count(lambda h: h['primitive']['scene_address'] if h['primitive'] else None),
        'by_dirtied_component_name': count(lambda h: h['dirtied_by_releasing_update']['name'] if h['dirtied_by_releasing_update'] else None),
        'by_selected_component_name': count(lambda h: h['selected_by_releasing_update']['name'] if h['selected_by_releasing_update'] else None),
        'by_in_scene_at_teardown': count(lambda h: h['in_scene_at_teardown']),
        'by_bin': count(lambda h: (h['mesh_pass'], h['bin_id']) if h['bin_id'] is not None else None),
        'by_rescued_by_stale_bin_rebuild': count(lambda h: h['rescued_by_stale_bin_scan_id'] is not None),
    }


def triage(db, address, max_frames, max_listed, sweep, buffer_id=None):
    meta_keys = ('schema_version', 'trace', 'trace_duration', 'symbols_resolved', 'analysis_complete')
    report = {'address': hex_address(address), 'meta': {k: db.meta.get(k) for k in meta_keys}}
    warnings = []
    if db.meta.get('schema_version') != SUPPORTED_SCHEMA_VERSION:
        warnings.append(f"schema_version {db.meta.get('schema_version')} differs from the supported {SUPPORTED_SCHEMA_VERSION}; results may be wrong")
    if db.meta.get('analysis_complete') == '0':
        warnings.append('the export timed out before the trace was fully analyzed: the data stops early, so holders may have released '
                        'the buffer later in the trace and the end of engine activity is not the crash time')
    if warnings:
        report['warnings'] = warnings

    instances = db.rows('SELECT * FROM uniform_buffers WHERE address = ? ORDER BY uniform_buffer_id', address)
    report['instances'] = [describe_buffer(db, instance) for instance in instances]
    if not instances:
        report['error'] = 'no uniform buffer was traced at this address'
        return report

    buffer = instances[-1]
    if buffer_id is not None:
        selected = [instance for instance in instances if instance['uniform_buffer_id'] == buffer_id]
        if not selected:
            report['error'] = f'buffer id {buffer_id} is not an instance at this address'
            return report
        buffer = selected[0]
    report['buffer'] = describe_buffer(db, buffer)
    proxy = db.proxy(buffer['owner_proxy_id'])
    if proxy is not None:
        report['owner_proxy'] = {
            'proxy_id': proxy['proxy_id'],
            'address': hex_address(proxy['address']),
            'name': proxy['name'],
            'create_time': proxy['create_time'],
            'create_observed': bool(proxy['create_observed']),
            'destroy_time': proxy['destroy_time'],
            'destroy_observed': bool(proxy['destroy_observed']),
            'last_serial_number': proxy['last_serial_number'],
            'num_recreations': proxy['num_recreations'],
        }

    assign = db.event(buffer['assign_event_id'])
    if assign is not None:
        report['assignment'] = {'event_id': assign['event_id'], 'time': assign['time'], 'thread': assign['thread_name'],
                                'serial_number': assign['serial_number'], 'feature_level': assign['feature_level']}

    release = db.event(buffer['release_event_id'])
    update_id = None
    if release is not None:
        entry = {'event_id': release['event_id'], 'type': release['type_name'], 'time': release['time'], 'thread': release['thread_name'],
                 'serial_number': release['serial_number'], 'update_id': release['update_id']}
        if release['type'] == db.event_types['UniformBufferReleased']:
            entry['how'] = 'released by an invalidation of the owner proxy'
            update_id = release['update_id']
            invalidation = db.event(release['invalidation_event_id'])
            if invalidation is not None:
                entry['invalidation_event_id'] = invalidation['event_id']
                entry['invalidation_callstack'] = db.callstack(invalidation['callstack_id'], max_frames)
        else:
            entry['how'] = 'replaced by an evaluation of the owner proxy without a traced invalidation'
        replacement = db.buffer(find_replacement(db, release, buffer['uniform_buffer_id']))
        entry['replacement'] = describe_buffer(db, replacement) if replacement else None
        report['release'] = entry
    else:
        report['release'] = None

    update = None
    if update_id is not None:
        update = gather_update(db, update_id, proxy, max_listed)
        if update.get('callstack_id') is not None:
            update['begin_callstack'] = db.callstack(update['callstack_id'], max_frames)
        report['update'] = update

    consumers = gather_consumers(db, buffer['uniform_buffer_id'])
    report['consumer_summary'] = summarize_consumers(consumers, buffer, release)
    holders = [gather_holder(db, consumer, buffer, release, update) for consumer in consumers if is_holder(consumer)]
    report['num_holders'] = len(holders)
    report['holder_groups'] = group_holders(holders) if holders else {}
    report['holders'] = holders

    report['activity'] = gather_activity(db, buffer)
    report['release_followup'] = gather_release_followup(db, consumers, release, update)
    report['owner_activity'] = gather_owner_activity(db, holders, release['time'] if release else None)
    report['stale_bin_scans'] = gather_stale_bin_scans(db)
    if sweep:
        report['sweep'] = gather_sweep(db, buffer['uniform_buffer_id'], max_listed)
    return report


def gather_stale_bin_scans(db):
    """What the editor's stale Nanite bin safety net did during the trace."""
    types = db.event_types
    return {
        'num_scans': db.row('SELECT COUNT(*) AS n FROM nanite_stale_bin_scans')['n'],
        'num_stale_bins': db.row('SELECT COUNT(*) AS n FROM events WHERE type = ?', types['NaniteStaleBinFound'])['n'],
        'num_stale_bins_without_marked_primitive': db.row('SELECT COUNT(*) AS n FROM v_stale_bins WHERE num_marked_primitives = 0')['n'],
        'num_marked_primitives': db.row('SELECT COUNT(*) AS n FROM events WHERE type = ?', types['NaniteStaleBinPrimitiveMarked'])['n'],
        'num_marks_without_stale_bin': db.row('SELECT COUNT(*) AS n FROM events WHERE type = ? AND uniform_buffer_id IS NULL',
                                              types['NaniteStaleBinPrimitiveMarked'])['n'],
        'num_consumers_released_by_rebuild': db.row('SELECT COUNT(*) AS n FROM v_consumers WHERE released_by_stale_bin_scan_id IS NOT NULL')['n'],
        'num_consumers_rescued': db.row(f'''
            SELECT COUNT(*) AS n FROM consumers c JOIN events reg ON reg.event_id = c.register_event_id JOIN events rel ON rel.event_id = c.release_event_id
            WHERE rel.stale_bin_scan_id IS NOT NULL AND {RESCUED_CONDITION}''')['n'],
    }


def format_value(value):
    if isinstance(value, float):
        return f'{value:.6f}'
    return 'NULL' if value is None else str(value)


def describe_capture(captured):
    if not captured:
        return 'none'
    return 'buffer {} at {}, serial {}, time {}'.format(
        captured['uniform_buffer_id'], captured['address'], captured['serial_number'], format_value(captured['time']))


def describe_replacement(replacement):
    if not replacement:
        return 'none traced'
    return 'id {} at {}, created {}'.format(replacement['uniform_buffer_id'], replacement['address'], format_value(replacement['create_time']))


def print_fields(fields, indent='  '):
    for key, value in fields.items():
        if isinstance(value, (dict, list)):
            continue
        print(f'{indent}{key}: {format_value(value)}')


def print_callstack(title, frames, indent='  '):
    if not frames:
        return
    print(f'{indent}{title}:')
    for frame in frames:
        location = f"{frame['symbol']}  [{frame['file']}:{frame['line']}]" if frame['symbol'] else f"{frame['address_hex']} ({frame['status']})"
        print(f"{indent}  #{frame['frame_index']:<2} {frame['module'] or '?'}!{location}")


def print_report(report, max_holders):
    print(f"== Stale pointer {report['address']}")
    print_fields(report['meta'])
    for warning in report.get('warnings', []):
        print(f'WARNING: {warning}')

    print(f"\n== Buffer instances at this address ({len(report['instances'])}; analyzing id {report['buffer']['uniform_buffer_id'] if 'buffer' in report else '-'})")
    for instance in report['instances']:
        print(f"  id {instance['uniform_buffer_id']}: created {format_value(instance['create_time'])}"
              f"{'' if instance['create_observed'] else ' (not observed)'}, destroyed {format_value(instance['destroy_time'])}"
              f"{'' if instance['destroy_observed'] or instance['destroy_time'] is None else ' (not observed)'}, owner proxy {format_value(instance['owner_proxy_id'])} {format_value(instance['owner_proxy_name'])}")
    if 'error' in report:
        print(f"\nERROR: {report['error']}")
        return

    print('\n== Owner proxy')
    if 'owner_proxy' in report:
        print_fields(report['owner_proxy'])
    else:
        print('  none traced (the buffer may not be a material uniform buffer)')

    if 'assignment' in report:
        print('\n== Assignment to the owner proxy')
        print_fields(report['assignment'])

    print('\n== Release by the owner')
    release = report['release']
    if release is None:
        print('  never released by its owner in the trace')
    else:
        print_fields(release)
        replacement = release.get('replacement')
        print('  replacement: ' + describe_replacement(replacement))
        print_callstack('invalidation callstack', release.get('invalidation_callstack', []))

    if 'update' in report:
        update = report['update']
        print(f"\n== Material update {update['update_id']}")
        print_fields(update)
        for material in update.get('materials', []):
            print(f"    material {material['material_interface_address']} {material['name']}")
        for instance in update.get('recached_instances', []):
            print(f"    recached instance {instance['instance_address']} {instance['name']}, render proxy {instance['proxy_id']} at "
                  f"{instance['render_proxy_address']}, time {format_value(instance['time'])}")
        for scene_update in update.get('scene_updates', []):
            print(f"    scene update {scene_update['scene_update_id']} ({scene_update['phase']}): enqueued {format_value(scene_update['enqueue_time'])}, "
                  f"executed {format_value(scene_update['execute_time'])}, {scene_update['num_scenes']} scene(s)")
        print_callstack('begin callstack', update.get('begin_callstack', []))

    print('\n== End of engine activity (trace_duration can run far past the crash)')
    print_fields(report['activity'])

    print('\n== Consumers of this buffer')
    print_fields(report['consumer_summary'])
    print(f"  holders (never released before the end of the trace, or released only by the stale bin rebuild): {report['num_holders']}")

    print('\n== Stale Nanite bin safety net (r.Nanite.MaterialBins.RefreshStaleMaterialUB) during the trace')
    print_fields(report['stale_bin_scans'])
    if report['stale_bin_scans']['num_scans'] == 0:
        print('  no scans: the safety net was disabled, or no material buffer was released')

    if report['holder_groups']:
        print('\n== Holder groups')
        for name, groups in report['holder_groups'].items():
            print(f'  {name}:')
            for key, count in groups[:10]:
                print(f'    {count} x {format_value(key)}')
            if len(groups) > 10:
                print(f'    ... {len(groups) - 10} more groups')

    followup = report['release_followup']
    if followup is not None:
        if followup['kind'] in ('recreate', 'static'):
            print('\n== Refresh done by the releasing update context')
        else:
            print('\n== Scene update after the release (removals come before additions within a scene update)')
        print_fields(followup)
        if 'from_first_add_to_end_of_trace' in followup:
            print('  from the first addition to the end of the trace:')
            print_fields(followup['from_first_add_to_end_of_trace'], '    ')

    if report['owner_activity']:
        print('\n== Scene activity of the holders\' owners after the release')
        for owner in report['owner_activity']:
            print(f"  {owner['owner_name']}:")
            print_fields({key: value for key, value in owner.items() if key != 'owner_name'}, '    ')

    if 'sweep' in report:
        sweep = report['sweep']
        print('\n== All consumers still holding a destroyed buffer at the end of the trace, or released only by the stale bin rebuild')
        print_fields(sweep)
        for name in ('by_owner_name', 'by_releasing_update'):
            print(f'  {name}:')
            for key, count in sweep[name][:10]:
                print(f'    {count} x {format_value(key)}')
            if len(sweep[name]) > 10:
                print(f"    ... {len(sweep[name]) - 10} more groups")
        print('  buffers:')
        for entry in sweep['buffers']:
            marker = '  <- analyzed' if entry['is_analyzed_buffer'] else ''
            rescued = f" ({entry['rescued_holders']} rescued)" if entry['rescued_holders'] else ''
            print(f"    id {entry['uniform_buffer_id']} at {entry['address']}: {entry['holders']} holders{rescued}, proxy {format_value(entry['owner_proxy_name'])}, "
                  f"destroyed {format_value(entry['destroy_time'])}, released by update {format_value(entry['releasing_update_id'])}{marker}")

    holders = report['holders']
    for holder in holders[:max_holders]:
        print(f"\n== Holder consumer {holder['consumer_id']}: {holder['rule']}")
        print(f"  reason: {holder['rule_reason']}")
        if holder['rescued_by_stale_bin_scan_id'] is not None:
            print(f"  rescued: released at {format_value(holder['release_time'])} by the Nanite bin rebuild of the stale bin scan at "
                  f"{format_value(holder['rescue_scan_time'])}; without the safety net it would still hold the buffer")
        print_fields({key: value for key, value in holder.items() if key not in ('rule', 'rule_reason')})
        if holder['primitive']:
            print('  scene info:')
            print_fields(holder['primitive'], '    ')
        dirtied = holder['dirtied_by_releasing_update']
        if dirtied:
            print('  dirtied by the releasing update:')
            print_fields(dirtied, '    ')
            for material in dirtied['used_materials']:
                print(f"      used material {material['material_interface_address']} {material['name']}")
        elif report.get('update', {}).get('kind') == 'shader_compile':
            print('  dirtied by the releasing update: no')
        selected = holder['selected_by_releasing_update']
        if selected:
            print('  selected by the releasing update for the static mesh rebuild:')
            print_fields(selected, '    ')
        elif report.get('update', {}).get('kind') == 'static':
            print('  selected by the releasing update for the static mesh rebuild: no')
        for other in holder['dirtied_by_releasing_update_other_proxy']:
            print(f"  releasing update dirtied the same PrimitiveId with a different scene proxy: {other['scene_proxy_address']} at {format_value(other['time'])}")
        if holder['dirtied_by_any_update']:
            print('  all updates dirtying this PrimitiveId + scene proxy: ' + ', '.join(f"{row['update_id']} at {format_value(row['time'])}" for row in holder['dirtied_by_any_update']))
        later = holder['later_scene_info']
        if later:
            print('  next scene info with the same PrimitiveId:')
            print_fields(later, '    ')
            captured = later['first_capture_of_same_material_proxy']
            print('    first capture of the same material proxy: ' + describe_capture(captured))
    if len(holders) > max_holders:
        print(f'\n... {len(holders) - max_holders} more holders not shown (use --max-holders or --json)')


def main():
    # Names and paths from the database can contain characters the console encoding can't represent (e.g. cp1252 when the output is
    # piped on Windows). Replace those instead of failing.
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, 'reconfigure'):
            stream.reconfigure(errors='replace')

    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('db')
    parser.add_argument('address')
    parser.add_argument('--json', action='store_true', help='print the full report as JSON')
    parser.add_argument('--max-holders', type=int, default=20, help='holders printed in detail in text mode')
    parser.add_argument('--frames', type=int, default=16, help='callstack frames printed')
    parser.add_argument('--max-listed', type=int, default=40, help='update materials and swept buffers listed')
    parser.add_argument('--no-sweep', action='store_true', help='skip the search for other consumers holding destroyed buffers')
    parser.add_argument('--buffer-id', type=int, help='analyze this buffer instance at the address instead of the latest one')
    args = parser.parse_args()

    try:
        address = parse_address(args.address)
    except ValueError:
        print(f'Invalid address: {args.address}', file=sys.stderr)
        return 1

    db = None
    try:
        db = Database(args.db)
        report = triage(db, address, args.frames, args.max_listed, not args.no_sweep, args.buffer_id)
    except (sqlite3.Error, KeyError, OSError) as error:
        # Missing tables, columns or event types usually mean the database was exported with another schema version.
        schema_version = db.meta.get('schema_version') if db is not None else None
        hint = ''
        if schema_version is not None and schema_version != SUPPORTED_SCHEMA_VERSION:
            hint = f' (the database has schema_version {schema_version}, this script supports {SUPPORTED_SCHEMA_VERSION})'
        print(f'Error reading {args.db}: {error!r}{hint}', file=sys.stderr)
        return 1

    if args.json:
        print(json.dumps(report, indent=2))
    else:
        print_report(report, args.max_holders)
    return 0 if 'error' not in report else 2


if __name__ == '__main__':
    sys.exit(main())

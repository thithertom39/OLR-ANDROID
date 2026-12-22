// Run with Node on an exported Android VFS (decoded UTF-8 config/ and
// scripts/) and the resolved settings LTX. This is a structural check.
// Lua predicates, speaker availability and script-generated IDs need runtime tests.
const fs = require('node:fs');
const path = require('node:path');
const [root, settings] = process.argv.slice(2);
const read = file => fs.readFileSync(file, 'utf8');
const ltx = read(settings);
const files = pattern => ltx.match(new RegExp('^' + pattern + '([^\\r\\n]+)', 'm'))[1].split(',');
function xml(file, stack = []) {
    const name = file.replaceAll('\\', '/').toLowerCase();
    if (stack.includes(name)) throw Error('recursive include ' + name);
    return read(path.join(root, 'config', name)).replace(/<!--[\s\S]*?-->/g, '')
        .replace(/^\s*#include\s+"([^"]+)"/gm, (_, sub) => xml(sub, [...stack, name]));
}
const load = file => xml('gameplay/' + file + '.xml');
const values = (body, tag) => Array.from(body.matchAll(
    new RegExp('<(' + tag + ')>\\s*([^<]*?)\\s*</\\1>', 'g')), m => m[2]);
const ids = (body, tag) => new Set(Array.from(body.matchAll(
    new RegExp('<' + tag + '\\s+[^>]*?\\bid\\s*=\\s*"([^"]+)"', 'g')), m => m[1]));
const uses = [], conditions = new Map();
const dialogs = new Map(), callbacks = new Map(), holes = [], duplicates = [];
const profiles = files('specific_characters_files=').map(load).join('\n');
const assigned = new Set(values(profiles, 'actor_dialog|start_dialog'));
const info = files('files=(?=info_portions,)').map(load).join('\n');
const tasks = load('game_tasks');
const flags = ids(info, 'info_portion'), taskIds = ids(tasks, 'game_task');
const unknown = (names, known) => [...new Set(names)].filter(name => !known.has(name));
let phrases = 0, edges = 0, reachable = 0, text = '';
function references(body, id, node, live) {
    if (live && assigned.has(id)) for (const flag of values(body, "give_info|has_info|dont_has_info|disable_info"))
        if (!flags.has(flag)) uses.push({id, node, flag});
    for (const key of values(body, 'action|precondition|init_func|script_text')) {
        if (!callbacks.has(key)) callbacks.set(key, []);
        callbacks.get(key).push({id, node, live, profile: assigned.has(id)});
    }
}
for (const file of files('files=(?=dialogs_test,)')) {
    const src = load(file);
    text += src;
    for (const [, id, body] of src.matchAll(/<dialog\s+[^>]*?\bid\s*=\s*"([^"]+)"[^>]*>([\s\S]*?)<\/dialog>/g)) {
        const graph = new Map(), seen = new Set();
        if (dialogs.has(id)) throw Error('duplicate dialog ' + id);
        dialogs.set(id, graph);
        conditions.set(id, body.split('<phrase_list>')[0]);
        references(body.split('<phrase_list>')[0], id, null, true);
        for (const [, node, block] of body.matchAll(/<phrase\s+[^>]*?\bid\s*=\s*"([^"]+)"[^>]*>([\s\S]*?)<\/phrase>/g)) {
            if (graph.has(node)) duplicates.push([id, node]);
            else graph.set(node, block);
        }
        const todo = graph.has('0') ? ['0'] : [];
        for (const node of todo) {
            if (seen.has(node) || !graph.has(node)) continue;
            seen.add(node);
            todo.push(...values(graph.get(node), 'next'));
        }
        reachable += seen.size;
        for (const [node, block] of graph) {
            phrases++;
            references(block, id, node, seen.has(node));
            for (const next of values(block, 'next')) {
                edges++;
                if (!graph.has(next)) holes.push({id, node, next, live: seen.has(node)});
            }
        }
    }
}
// Model the actual XML conditions. External events and Lua predicates must
// be supplied explicitly. No attempt to infer them from dialog names.
function route(id, state, predicates = []) {
    const accepts = body => values(body, 'has_info').every(key => state.has(key)) &&
        values(body, 'dont_has_info').every(key => !state.has(key)) &&
        values(body, 'precondition').every(key => predicates.includes(key));
    if (!accepts(conditions.get(id))) return false;
    const graph = dialogs.get(id);
    const visited = new Set();
    let node = '0';
    while (node !== undefined) {
        if (visited.has(node)) throw Error('cycle in route ' + id);
        visited.add(node);
        const block = graph.get(node);
        if (!accepts(block)) throw Error('unmet condition ' + id + '/' + node);
        for (const key of values(block, 'give_info')) state.add(key);
        for (const key of values(block, 'disable_info')) state.delete(key);
        node = values(block, 'next').find(k => accepts(graph.get(k)));
    }
    return true;
}
function testCordon() {
    const assert = require('node:assert/strict');
    const state = new Set(['kv_3_done']);
    function step(id, flag, ...conditions) {
        assert(!state.has(flag));
        assert(route(id, state, conditions), id);
        assert(state.has(flag), flag);
    }
    step('stader_kv_4', 'esc_olr_kvest_4');
    step('dialog_4_comandir_talk', 'esc_contr_spawn');
    assert(!route('dialog_4_comandir_medkit', state));
    state.add('kv_4_ubil_kontr');
    assert(route('dialog_4_comandir_medkit', state));
    assert(!state.has('kv_4_help'));
    step('dialog_4_comandir_medkit', 'kv_4_help', 'dialogs.actor_have_medkit');
    assert(!route('dialog_4_done', state));
    state.add('kv_4_prisel');
    step('dialog_4_done', 'kv_4_done');
    step('dialog_5_start', 'kvest_esc_5_dialog_start');
    assert(!route('dialog_5_lis_talk', state));
    step('dialog_5_lis_talk', 'olr_5_have', 'nick.precond_patrons');
    assert(!route('dialog_5_done', state));
    step('dialog_5_done', 'olr_5_done', 'nick.precond_artshar');
    step('stader_kv_6', 'medpribor_kvest_start');
    return [...state];
}
const result = {cordon: testCordon(),dialogs: dialogs.size, phrases, reachable, edges, duplicates, holes,
    flags: flags.size, tasks: taskIds.size, callbacks: callbacks.size,
    unknownDialogs: unknown(assigned, dialogs),
    unknownTasks: unknown(values(info, 'task'), taskIds),
    unknownFlags: unknown(values(text, 'give_info|has_info|dont_has_info|disable_info')
        .concat(values(tasks, 'infoportion_[a-z_]+')), flags),
    uses, references: Object.fromEntries(callbacks)};
console.log(JSON.stringify(result, null, 2));
if (holes.some(e => e.live)) process.exitCode = 1;


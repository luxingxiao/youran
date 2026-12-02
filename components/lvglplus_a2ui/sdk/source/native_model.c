/* SPDX-License-Identifier: Apache-2.0 */
#include "native_internal.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

int lvp_xml_signal_index(const lvp_schema *schema, const char *name) {
    for (unsigned i = 0; i < schema->signal_count; i++)
        if (!strcmp(schema->signals[i].name, name))
            return (int)i;
    return -1;
}
static double numeric(builder *b, const char *text, double fallback) {
    if (!*text)
        return fallback;
    if (!strcmp(text, "true"))
        return 1;
    if (!strcmp(text, "false"))
        return 0;
    char *end;
    double value = strtod(text, &end);
    if (*end || !isfinite(value))
        lvp_xml_reject(b, "invalid numeric value");
    return value;
}
typedef struct {
    const char *token;
    unsigned precedence, op;
} binary_op;
static const binary_op operators[] = {
    {"||", 1, LVP_OR}, {"&&", 2, LVP_AND}, {"==", 3, LVP_EQ}, {"!=", 3, LVP_NE}, {">=", 4, LVP_GE},
    {"<=", 4, LVP_LE}, {">", 4, LVP_GT},   {"<", 4, LVP_LT},  {"+", 5, LVP_ADD}, {"-", 5, LVP_SUB},
    {"*", 6, LVP_MUL}, {"/", 6, LVP_DIV},  {"%", 6, LVP_MOD}};
typedef struct {
    const char *p;
    lvp_instruction code[LVP_CODE_MAX];
    unsigned count;
} expression;
static void spaces(expression *e) {
    while (isspace((unsigned char)*e->p))
        e->p++;
}
static void emit(builder *b, expression *e, unsigned op, unsigned index, double value) {
    if (e->count == LVP_CODE_MAX)
        lvp_xml_reject(b, "expression is too long");
    e->code[e->count++] = (lvp_instruction){op, index, value};
}
typedef struct {
    const char *name;
    unsigned arity, op;
} math_function;
static const math_function functions[] = {
    {"sin", 1, LVP_SIN},     {"cos", 1, LVP_COS},     {"abs", 1, LVP_ABS},    {"sqrt", 1, LVP_SQRT},
    {"floor", 1, LVP_FLOOR}, {"ceil", 1, LVP_CEIL},   {"min", 2, LVP_MIN},    {"max", 2, LVP_MAX},
    {"hypot", 2, LVP_HYPOT}, {"atan2", 2, LVP_ATAN2}, {"clamp", 3, LVP_CLAMP}};
static int matches(const char *name, const char *start, size_t len) {
    return strlen(name) == len && !strncmp(name, start, len);
}
static void parse_expr(builder *b, expression *e, unsigned min_prec, unsigned depth) {
    if (depth > 32)
        lvp_xml_reject(b, "expression is too deeply nested");
    spaces(e);
    if (*e->p == '(') {
        ++e->p;
        parse_expr(b, e, 1, depth + 1);
        spaces(e);
        if (*e->p++ != ')')
            lvp_xml_reject(b, "expected closing parenthesis");
    } else if (*e->p == '!' || *e->p == '-') {
        char sign = *e->p++;
        parse_expr(b, e, 7, depth + 1);
        emit(b, e, sign == '!' ? LVP_NOT : LVP_NEG, 0, 0);
    } else if (isalpha((unsigned char)*e->p) || *e->p == '_') {
        const char *begin = e->p++;
        while (isalnum((unsigned char)*e->p) || *e->p == '_' || *e->p == '.')
            e->p++;
        size_t n = (size_t)(e->p - begin);
        spaces(e);
        if (*e->p == '(') {
            const math_function *fn = NULL;
            for (unsigned i = 0; i < sizeof(functions) / sizeof(*functions); ++i)
                if (matches(functions[i].name, begin, n))
                    fn = functions + i;
            if (!fn)
                lvp_xml_reject(b, "unknown expression function");
            ++e->p;
            for (unsigned i = 0; i < fn->arity; ++i) {
                parse_expr(b, e, 1, depth + 1);
                if (*e->p++ != (i + 1 == fn->arity ? ')' : ','))
                    lvp_xml_reject(b, "invalid function arguments");
            }
            emit(b, e, fn->op, 0, 0);
        } else if (matches("true", begin, n) || matches("false", begin, n))
            emit(b, e, LVP_CONST, 0, matches("true", begin, n));
        else {
            int i = -1;
            for (unsigned j = 0; j < b->result.signal_count; ++j)
                if (matches(b->result.signals[j].name, begin, n)) {
                    i = (int)j;
                    break;
                }
            if (i < 0)
                lvp_xml_reject(b, "unknown expression signal");
            if (b->result.signals[i].type == LVP_STRING)
                lvp_xml_reject(b, "string signal in numeric expression");
            emit(b, e, LVP_LOAD, (unsigned)i, 0);
        }
    } else {
        char *end;
        double v = strtod(e->p, &end);
        if (end == e->p || !isfinite(v))
            lvp_xml_reject(b, "expected expression operand");
        e->p = end;
        emit(b, e, LVP_CONST, 0, v);
    }
    for (;;) {
        spaces(e);
        const binary_op *op = NULL;
        for (size_t i = 0; i < sizeof(operators) / sizeof(*operators); i++) {
            if (!strncmp(e->p, operators[i].token, strlen(operators[i].token))) {
                op = operators + i;
                break;
            }
        }
        if (!op || op->precedence < min_prec)
            break;
        e->p += strlen(op->token);
        if (op->op == LVP_AND || op->op == LVP_OR) {
            unsigned branch = e->count;
            emit(b, e, LVP_JUMP_FALSE, 0, 0);
            if (op->op == LVP_OR) {
                emit(b, e, LVP_CONST, 0, 1);
                emit(b, e, LVP_JUMP, 0, 0);
                e->code[branch].signal = 2;
            }
            parse_expr(b, e, op->precedence + 1, depth + 1);
            emit(b, e, LVP_NOT, 0, 0);
            emit(b, e, LVP_NOT, 0, 0);
            if (op->op == LVP_AND) {
                emit(b, e, LVP_JUMP, 1, 0);
                e->code[branch].signal = e->count - branch - 1;
                emit(b, e, LVP_CONST, 0, 0);
            } else
                e->code[branch + 2].signal = e->count - branch - 3;
        } else {
            parse_expr(b, e, op->precedence + 1, depth + 1);
            emit(b, e, op->op, 0, 0);
        }
    }
    if (min_prec == 1 && *e->p == '?') {
        ++e->p;
        unsigned condition = e->count;
        emit(b, e, LVP_JUMP_FALSE, 0, 0);
        parse_expr(b, e, 1, depth + 1);
        if (*e->p++ != ':')
            lvp_xml_reject(b, "expected ':' after conditional");
        unsigned end = e->count;
        emit(b, e, LVP_JUMP, 0, 0);
        e->code[condition].signal = e->count - condition - 1;
        parse_expr(b, e, 1, depth + 1);
        e->code[end].signal = e->count - end - 1;
    }
}
static const lvp_instruction *compile_code(builder *b, expression **work, const char *text, uint32_t *count) {
    if (!*work)
        *work = lvp_xml_reserve(b, &b->scratch, sizeof(**work));
    expression *e = *work;
    e->count = 0;
    e->p = text;
    parse_expr(b, e, 1, 0);
    if (*e->p)
        lvp_xml_reject(b, "unsupported expression operator");
    *count = e->count;
    size_t bytes = e->count * sizeof(*e->code);
    return memcpy(lvp_xml_reserve(b, &b->schema, bytes), e->code, bytes);
}

static const char *clock_signal(builder *b, const char *name) {
    size_t len = strlen(name);
    if (!len || len > 250)
        lvp_xml_reject(b, "invalid clock name");
    char *s = lvp_xml_reserve(b, &b->scratch, len + 4);
    memcpy(s, name, len);
    memcpy(s + len, ".ms", 4);
    return s;
}
static int signal_ref(builder *b, const char *name) {
    if (!*name)
        return -1;
    int i = lvp_xml_signal_index(&b->result, name);
    if (i < 0)
        lvp_xml_reject(b, "unknown model signal");
    return i;
}
static void compile_action(builder *b, expression **work, element *e, lvp_action_def *a) {
    const char *guard = lvp_xml_attr(e, "guard");
    a->guard = compile_code(b, work, *guard ? guard : "true", &a->guard_count);
    unsigned n = 0;
    for (element *v = e->child; v; v = v->next)
        ++n;
    if (!n || n > LVP_ASSIGNMENT_MAX)
        lvp_xml_reject(b, "invalid action size");
    lvp_assignment *sets = lvp_xml_reserve(b, &b->schema, n * sizeof(*sets));
    a->assignments = sets;
    for (element *v = e->child; v; v = v->next) {
        b->line = v->line;
        if (strcmp(v->tag, "set") || v->child)
            lvp_xml_reject(b, "action children must be set; put conditions in the action guard attribute");
        lvp_xml_check_attrs(b, v, "target expression");
        int target = signal_ref(b, lvp_xml_attr(v, "target"));
        if (target < 0)
            lvp_xml_reject(b, "missing assignment target");
        if (b->result.signals[target].type == LVP_STRING)
            lvp_xml_reject(b, "actions only set numbers or booleans; use hidden bindings for status messages");
        for (unsigned j = 0; j < a->assignment_count; ++j)
            if (sets[j].target == (unsigned)target)
                lvp_xml_reject(b, "duplicate assignment target");
        lvp_assignment *set = sets + a->assignment_count++;
        set->target = (unsigned)target;
        set->code = compile_code(b, work, lvp_xml_attr(v, "expression"), &set->code_count);
    }
}
void lvp_xml_compile_model(builder *b, element *root) {
    if (strcmp(root->tag, "model") || strcmp(lvp_xml_attr(root, "version"), "1"))
        lvp_xml_reject(b, "expected model version 1");
    lvp_xml_check_attrs(b, root, "version");
    unsigned ns = 0, nc = 0, na = 0, nk = 0, nt = 0;
    for (element *e = root->child; e; e = e->next) {
        b->line = e->line;
        const char *attrs = NULL;
        if (!strcmp(e->tag, "signal")) {
            ++ns;
            attrs = "name type unit initial timeoutMs choices";
        } else if (!strcmp(e->tag, "computed")) {
            ++ns;
            attrs = "name type unit initial timeoutMs choices expression";
        } else if (!strcmp(e->tag, "command")) {
            ++nc;
            attrs = "name target value";
        } else if (!strcmp(e->tag, "action")) {
            ++nc;
            ++na;
            attrs = "name guard";
        } else if (!strcmp(e->tag, "clock")) {
            ++ns;
            ++nk;
            attrs = "name running rate";
        } else if (!strcmp(e->tag, "timer")) {
            ++nt;
            attrs = "clock intervalMs command";
        } else
            lvp_xml_reject(b, "unsupported native model element");
        lvp_xml_check_attrs(b, e, attrs);
        if (e->child && strcmp(e->tag, "action"))
            lvp_xml_reject(b, "unexpected nested model element");
    }
    if (ns > LVP_SIGNAL_MAX || nc > 256 || na > LVP_ACTION_MAX || nk > LVP_CLOCK_MAX || nt > LVP_TIMER_MAX)
        lvp_xml_reject(b, "model limit exceeded");
    lvp_program *program = lvp_xml_reserve(b, &b->schema, sizeof(*program));
    lvp_action_def *actions = lvp_xml_reserve(b, &b->schema, na * sizeof(*actions));
    lvp_clock_def *clocks = lvp_xml_reserve(b, &b->schema, nk * sizeof(*clocks));
    lvp_timer_def *timers = lvp_xml_reserve(b, &b->schema, nt * sizeof(*timers));
    program->actions = actions;
    program->clocks = clocks;
    program->timers = timers;
    if (na || nk || nt)
        b->result.program = program;
    lvp_signal_def *signals = lvp_xml_reserve(b, &b->schema, ns * sizeof(*signals));
    uint32_t *order = lvp_xml_reserve(b, &b->schema, ns * sizeof(*order));
    lvp_command_def *commands = lvp_xml_reserve(b, &b->schema, nc * sizeof(*commands));
    b->result.signals = signals;
    b->result.evaluation_order = order;
    b->result.commands = commands;
    for (element *e = root->child; e; e = e->next) {
        b->line = e->line;
        if (strcmp(e->tag, "signal") && strcmp(e->tag, "computed") && strcmp(e->tag, "clock"))
            continue;
        const char *name = lvp_xml_attr(e, "name"), *type = lvp_xml_attr(e, "type");
        if (!strcmp(e->tag, "clock"))
            name = clock_signal(b, name);
        if (!*name || lvp_xml_signal_index(&b->result, name) >= 0)
            lvp_xml_reject(b, "missing or duplicate signal name");
        lvp_signal_def *s = signals + b->result.signal_count++;
        s->name = lvp_xml_copy_text(b, &b->schema, name);
        if (!*type || !strcmp(type, "number"))
            s->type = LVP_NUMBER;
        else if (!strcmp(type, "integer"))
            s->type = LVP_INTEGER;
        else if (!strcmp(type, "boolean"))
            s->type = LVP_BOOLEAN;
        else if (!strcmp(type, "enum")) {
            s->type = LVP_ENUM;
            const char *raw = lvp_xml_attr(e, "choices");
            size_t length = strlen(raw) + 1;
            char *choices = memcpy(lvp_xml_reserve(b, &b->schema, length), raw, length);
            unsigned count = 1;
            for (char *p = choices; *p; p++)
                if (*p == '|')
                    count++;
            if (count > 256)
                lvp_xml_reject(b, "too many enum choices");
            const char **names = lvp_xml_reserve(b, &b->schema, count * sizeof(*names));
            for (char *p = choices; p;) {
                char *next = strchr(p, '|');
                if (next)
                    *next++ = 0;
                if (*p)
                    names[s->choice_count++] = p;
                p = next;
            }
            if (!s->choice_count)
                lvp_xml_reject(b, "expected enum choices");
            s->choices = names;
        } else if (!strcmp(type, "string"))
            s->type = LVP_STRING;
        else
            lvp_xml_reject(b, "unsupported signal type");
        s->unit = lvp_xml_copy_text(b, &b->schema, lvp_xml_attr(e, "unit"));
        const char *initial = lvp_xml_attr(e, "initial");
        s->text = s->type == LVP_STRING ? lvp_xml_copy_text(b, &b->schema, initial) : "";
        if (s->type != LVP_STRING)
            s->initial = numeric(b, initial, 0);
        double timeout = numeric(b, lvp_xml_attr(e, "timeoutMs"), 0);
        if (timeout < 0 || timeout > UINT32_MAX || floor(timeout) != timeout)
            lvp_xml_reject(b, "invalid timeout");
        s->timeout_ms = (uint32_t)timeout;
    }
    unsigned i = 0;
    expression *expr = NULL;
    for (element *e = root->child; e; e = e->next) {
        b->line = e->line;
        if (!strcmp(e->tag, "timer")) {
            lvp_timer_def *t = timers + program->timer_count++;
            const char *clock = lvp_xml_attr(e, "clock");
            t->clock = *clock ? signal_ref(b, clock_signal(b, clock)) : -1;
            double ms = numeric(b, lvp_xml_attr(e, "intervalMs"), 0);
            if (floor(ms) != ms || ms < 40 || ms > 3600000)
                lvp_xml_reject(b, "timer interval must be 40..3600000 ms");
            t->interval_ms = (uint32_t)ms;
            t->command = lvp_xml_copy_text(b, &b->schema, lvp_xml_attr(e, "command"));
        } else if (!strcmp(e->tag, "command") || !strcmp(e->tag, "action")) {
            lvp_command_def *c = commands + b->result.command_count++;
            if (!*lvp_xml_attr(e, "name"))
                lvp_xml_reject(b, "missing command name");
            for (unsigned j = 0; j + 1 < b->result.command_count; j++)
                if (!strcmp(commands[j].name, lvp_xml_attr(e, "name")))
                    lvp_xml_reject(b, "duplicate command name");
            c->name = lvp_xml_copy_text(b, &b->schema, lvp_xml_attr(e, "name"));
            c->signal = -1;
            if (!strcmp(e->tag, "action")) {
                lvp_action_def *action = actions + program->action_count++;
                action->name = c->name;
                compile_action(b, &expr, e, action);
            }
            if (*lvp_xml_attr(e, "target")) {
                c->signal = lvp_xml_signal_index(&b->result, lvp_xml_attr(e, "target"));
                if (c->signal < 0)
                    lvp_xml_reject(b, "unknown command target");
            }
            c->value = numeric(b, lvp_xml_attr(e, "value"), 0);
        } else {
            if (!strcmp(e->tag, "computed")) {
                if (signals[i].type == LVP_STRING)
                    lvp_xml_reject(b, "computed strings are unsupported");
                signals[i].code =
                    compile_code(b, &expr, lvp_xml_attr(e, "expression"), &signals[i].code_count);
            } else if (!strcmp(e->tag, "clock")) {
                lvp_clock_def *k = clocks + program->clock_count++;
                k->signal = i;
                k->running = signal_ref(b, lvp_xml_attr(e, "running"));
                k->rate = signal_ref(b, lvp_xml_attr(e, "rate"));
            }
            ++i;
        }
    }
    // Periodic work stays on the device. A timer must never submit network requests.
    for (unsigned t = 0; t < nt; ++t) {
        unsigned a = 0;
        while (a < na && strcmp(actions[a].name, timers[t].command))
            ++a;
        if (a == na)
            lvp_xml_reject(b, "timer requires a local action");
    }
    unsigned sorted = 0;
    unsigned char seen[LVP_SIGNAL_MAX] = {0};
    while (sorted < ns) {
        unsigned previous = sorted;
        for (i = 0; i < ns; i++) {
            if (seen[i])
                continue;
            unsigned j = 0;
            for (; j < signals[i].code_count; j++) {
                lvp_instruction ins = signals[i].code[j];
                if (ins.op == LVP_LOAD && !seen[ins.signal])
                    break;
            }
            if (j == signals[i].code_count) {
                order[sorted++] = i;
                seen[i] = 1;
            }
        }
        if (previous == sorted)
            lvp_xml_reject(b, "cyclic computed signals");
    }
}

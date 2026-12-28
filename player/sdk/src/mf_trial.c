/* frontend/src/mf_trial.c - trial start of NW-A55: parser and commands.
 *
 * Kept separate from mf_domains.c / mf_commands_domains.c to stay well under
 * the A10 line limit and preserve A12 symbol hygiene (`mf_*` / `mf__*` only).
 * Models without a trial start answer METHOD_NOT_FOUND to trial.get, which
 * leaves the view as it is: present == false.
 */
#include "mf_internal.h"

#include <string.h>

static bool j_bool(const JsonVal *o, const char *k, bool def) {
    const JsonVal *v = json_get(o, k);
    return v && v->type == JSON_BOOL ? v->bval != 0 : def;
}

void mf__parse_trial(const JsonVal *root, MfTrialView *out) {
    if (!root || root->type != JSON_OBJ || !out) return;
    memset(out, 0, sizeof(*out));
    out->present = true;
    /* An answer without the field must not pass for a confirmation. */
    out->active = j_bool(root, "active", true);
    out->left = (int32_t)json_int_or(json_get(root, "left"), -1);
    out->timer_ok = j_bool(root, "timer_ok", false);
    out->ending = j_bool(root, "ending", false);
    out->saving = j_bool(root, "saving", false);
    out->failed = j_bool(root, "failed", false);
    out->hold = (int32_t)json_int_or(json_get(root, "hold"), 0);
}

void mf__apply_trial_event(MfClient *mf, const JsonVal *data) {
    if (!mf || !data) return;
    mf__parse_trial(data, &mf->view.trial);
    mf->view.dirty |= MF_DIRTY_TRIAL;
    mf__emit_ext(mf, MF_EXT_TRIAL, MF_DIRTY_TRIAL);
}

MfError mf_trial_shown(MfClient *mf, bool on) {
    return mf__read_call(mf, "trial.shown", on ? "{\"on\":true}" : "{\"on\":false}");
}

MfError mf_cmd_trial_confirm(MfClient *mf, MfOpId *op_out) {
    return mf__command(mf, "trial.confirm", "{}", op_out);
}

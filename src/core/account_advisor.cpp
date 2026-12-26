#include "account_advisor.hpp"

#include <algorithm>

namespace aqs {

BucketHealth classify_bucket_health(const ProjectedBucketView& view) {
    if (view.remaining_pct < 0 || view.pct_provenance == QuotaProvenance::Unknown) {
        return BucketHealth::Unknown;
    }
    if (view.stale || view.reset_elapsed) {
        return BucketHealth::Stale;
    }
    if (view.remaining_pct == 0) {
        return BucketHealth::Exhausted;
    }
    return BucketHealth::Healthy;
}

AccountQuotaAssessment assess_account_quota(const AccountProfile& profile,
                                            SwitchMode switch_mode,
                                            int64_t now_epoch) {
    AccountQuotaAssessment a;
    a.profile_id = profile.id;
    a.profile_label = profile.label;
    a.is_ready_to_switch = profile.has_snapshot || (switch_mode == SwitchMode::IsolatedDataDir);

    a.weekly_view = project_quota_bucket(profile.quota.weekly,
                                         profile.quota.captured_at_epoch,
                                         now_epoch,
                                         false);
    a.five_hour_view = project_quota_bucket(profile.quota.five_hour,
                                            profile.quota.captured_at_epoch,
                                            now_epoch,
                                            true);

    a.weekly_health = classify_bucket_health(a.weekly_view);
    a.five_hour_health = classify_bucket_health(a.five_hour_view);

    const bool w_ex = (a.weekly_health == BucketHealth::Exhausted);
    const bool f_ex = (a.five_hour_health == BucketHealth::Exhausted);

    if (w_ex || f_ex) {
        a.overall_status = AccountHealthStatus::Exhausted;
        if (w_ex && f_ex) {
            a.exhaustion_reason = ExhaustionReason::BothExhausted;
        } else if (w_ex) {
            a.exhaustion_reason = ExhaustionReason::WeeklyExhausted;
        } else {
            a.exhaustion_reason = ExhaustionReason::FiveHourExhausted;
        }
        return a;
    }

    if (a.weekly_health == BucketHealth::Stale || a.five_hour_health == BucketHealth::Stale) {
        a.overall_status = AccountHealthStatus::Stale;
        return a;
    }

    if (a.weekly_health == BucketHealth::Healthy && a.five_hour_health == BucketHealth::Healthy) {
        a.overall_status = AccountHealthStatus::Healthy;
        return a;
    }

    // Either both buckets are Unknown, or one bucket is Unknown and the other is Healthy.
    // We never assume an unknown bucket is healthy or exhausted.
    a.overall_status = AccountHealthStatus::Unknown;
    return a;
}

RecommendationResult evaluate_account_recommendation(const std::vector<AccountProfile>& profiles,
                                                     SwitchMode switch_mode,
                                                     const std::string& active_profile_id,
                                                     int64_t now_epoch) {
    RecommendationResult res;
    res.active_profile_id = active_profile_id;

    const AccountProfile* active = nullptr;
    for (const auto& p : profiles) {
        if (p.id == active_profile_id) {
            active = &p;
            break;
        }
    }
    if (!active) {
        res.status = RecommendationStatus::ActiveUnknown;
        return res;
    }

    res.active_profile_label = active->label;
    AccountQuotaAssessment active_eval = assess_account_quota(*active, switch_mode, now_epoch);

    if (active_eval.overall_status == AccountHealthStatus::Healthy) {
        res.status = RecommendationStatus::NoActionNeeded;
        return res;
    }
    if (active_eval.overall_status == AccountHealthStatus::Stale) {
        res.status = RecommendationStatus::ActiveStale;
        return res;
    }
    if (active_eval.overall_status == AccountHealthStatus::Unknown) {
        res.status = RecommendationStatus::ActiveUnknown;
        return res;
    }

    // Active account is freshly Exhausted on weekly, five-hour, or both.
    res.exhaustion_reason = active_eval.exhaustion_reason;

    const AccountQuotaAssessment* best = nullptr;
    AccountQuotaAssessment best_storage;

    for (const auto& p : profiles) {
        if (p.id == active->id) continue;
        AccountQuotaAssessment cand = assess_account_quota(p, switch_mode, now_epoch);
        if (!cand.is_healthy_candidate()) continue;

        if (!best) {
            best_storage = cand;
            best = &best_storage;
            continue;
        }

        // Prefer the candidate with the highest bottleneck (min of weekly & 5h),
        // breaking ties by higher weekly %, then higher 5-hour %.
        int cand_min = std::min(cand.weekly_view.remaining_pct, cand.five_hour_view.remaining_pct);
        int best_min = std::min(best->weekly_view.remaining_pct, best->five_hour_view.remaining_pct);

        if (cand_min > best_min ||
            (cand_min == best_min && cand.weekly_view.remaining_pct > best->weekly_view.remaining_pct) ||
            (cand_min == best_min && cand.weekly_view.remaining_pct == best->weekly_view.remaining_pct &&
             cand.five_hour_view.remaining_pct > best->five_hour_view.remaining_pct)) {
            best_storage = cand;
            best = &best_storage;
        }
    }

    if (best) {
        res.status = RecommendationStatus::ExhaustedWithCandidate;
        res.recommended_profile_id = best->profile_id;
        res.recommended_profile_label = best->profile_label;
        res.recommended_weekly_pct = best->weekly_view.remaining_pct;
        res.recommended_five_hour_pct = best->five_hour_view.remaining_pct;
    } else {
        res.status = RecommendationStatus::ExhaustedNoCandidate;
    }

    return res;
}


SwitchWorkflowOutcome run_safe_switch_workflow(ProfileEngine& engine,
                                               const std::string& current_active_profile_id,
                                               const std::string& target_profile_id,
                                               bool from_recommendation,
                                               int64_t now_epoch,
                                               const SwitchWorkflowCallbacks& cb) {
    SwitchWorkflowOutcome out;
    out.active_profile_id = current_active_profile_id;

    const AccountProfile* target = engine.find_profile(target_profile_id);
    if (!target) {
        out.status_code = "target_not_found";
        out.status_message = "Target profile not found.";
        out.is_error = true;
        return out;
    }

    if (from_recommendation) {
        RecommendationResult rec = evaluate_account_recommendation(
            engine.config().profiles,
            engine.config().switch_mode,
            current_active_profile_id,
            now_epoch);
        if (!rec.has_recommendation() || rec.recommended_profile_id != target_profile_id) {
            out.status_code = "recommendation_invalid";
            out.cancelled = true;
            return out;
        }
        if (!cb.confirm_recommendation || !cb.confirm_recommendation(rec)) {
            out.status_code = "recommendation_declined";
            out.cancelled = true;
            return out;
        }
    }

    PreSwitchChoice choice = cb.ask_preswitch
                                 ? cb.ask_preswitch(target->label)
                                 : PreSwitchChoice::Cancel;
    if (choice == PreSwitchChoice::Cancel) {
        out.status_code = "cancelled";
        out.cancelled = true;
        return out;
    }

    if (choice == PreSwitchChoice::CreateCheckpointThenSwitch) {
        out.checkpoint_attempted = true;
        std::string cur_lbl;
        if (const AccountProfile* cur = engine.find_profile(current_active_profile_id)) {
            cur_lbl = cur->label;
        }
        std::string chk_msg;
        bool saved = cb.create_checkpoint
                         ? cb.create_checkpoint(current_active_profile_id, cur_lbl, chk_msg)
                         : false;
        out.checkpoint_saved = saved;
        if (!saved) {
            // Mandatory safety rule: if checkpoint creation/save fails, DO NOT switch accounts.
            out.status_code = "checkpoint_failed";
            out.status_message = chk_msg;
            out.is_error = true;
            return out;
        }
    }

    OperationResult res = engine.switch_to_profile(target_profile_id, cb.on_progress);
    if (res.ok) {
        out.switched = true;
        out.active_profile_id = target_profile_id;
        out.status_code = "switched";
        out.status_message = res.message;
        out.is_error = false;
    } else {
        out.switched = false;
        out.active_profile_id = current_active_profile_id;
        out.status_code = res.code;
        out.status_message = res.message;
        out.is_error = true;
    }
    return out;
}

} // namespace aqs

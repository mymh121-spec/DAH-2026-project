//! Narrow in-process SIL gate. Never returns commands or accepts a model policy override.
use crate::{decide_action, parse_situation, FinalAction, PlatformMode};

const PLATFORMS: [PlatformMode; 5] = [
    PlatformMode::UavLowValue,
    PlatformMode::UavHighValue,
    PlatformMode::UgvWheeled,
    PlatformMode::UgvHalfTrack,
    PlatformMode::UgvTracked,
];

fn evaluate(platform: u8, data: &[u8]) -> Option<bool> {
    let platform = *PLATFORMS.get(platform as usize)?;
    let input = parse_situation(std::str::from_utf8(data).ok()?).ok()?;
    // The local policy permits only a nominal, effect-free simulation. The
    // model-supplied list can veto that permission, never extend it.
    let nominal = input.response.situation_code == "NOMINAL"
        && input.response.priority == "LOW"
        && input.threat.severity == "LOW"
        && input.threat.detected_effects.is_empty()
        && input.response.action_code == "CONTINUE";
    Some(
        nominal
            && decide_action(platform, &input).ok()?.final_action
                == FinalAction::ContinueNominalOperation,
    )
}

/// 0 invalid, 1 held, 2 nominal simulation. No ownership crosses the FFI.
///
/// # Safety
/// The caller must provide a readable buffer of len bytes for this call.
#[no_mangle]
pub unsafe extern "C" fn sil_evaluate(platform: u8, ptr: *const u8, len: usize) -> u8 {
    if ptr.is_null() || !(1..=4096).contains(&len) {
        return 0;
    }
    std::panic::catch_unwind(|| {
        let bytes = unsafe { std::slice::from_raw_parts(ptr, len) };
        evaluate(platform, bytes).map_or(0, |permit| 1 + u8::from(permit))
    })
    .unwrap_or(0)
}

#[cfg(test)]
mod tests {
    use super::*;
    const FIXTURE: &[u8] = include_bytes!("../examples/decision.json");

    #[test]
    fn local_gate_cannot_be_widened() {
        for platform in 0..5 {
            assert_eq!(evaluate(platform, FIXTURE), Some(true));
            let mut input: serde_json::Value = serde_json::from_slice(FIXTURE).unwrap();
            input["response"]["allowed_control_intent"] =
                serde_json::json!(["CONTINUE", "REPOSITION", "RETURN_TO_BASE"]);
            input["threat"]["severity"] = "HIGH".into();
            assert_eq!(
                evaluate(platform, input.to_string().as_bytes()),
                Some(false)
            );
            input["threat"]["severity"] = "LOW".into();
            input["response"]["allowed_control_intent"] = serde_json::json!([]);
            assert_eq!(
                evaluate(platform, input.to_string().as_bytes()),
                Some(false)
            );
            input["response"]["weapon_control"] = true.into();
            assert_eq!(evaluate(platform, input.to_string().as_bytes()), None);
        }
        assert_eq!(evaluate(5, FIXTURE), None);
        assert_eq!(evaluate(0, b"{}"), None);
    }
}

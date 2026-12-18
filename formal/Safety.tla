------------------------------ MODULE Safety ------------------------------
EXTENDS Naturals
VARIABLES mode, hb, decision, reviewed, cause
vars == <<mode, hb, decision, reviewed, cause>>

Init == /\ mode = "INIT"
        /\ hb = 0 /\ decision = 0 /\ reviewed = FALSE
        /\ cause = "boot"

Fault(c) == /\ mode' = "SAFE_FALLBACK"
            /\ hb' = 0 /\ decision' = 0 /\ reviewed' = FALSE
            /\ cause' = c

Refresh(h, d) == /\ hb' = h /\ decision' = d
                 /\ mode' = IF mode = "INIT" /\ h > 0 /\ d > 0
                            THEN "READY" ELSE mode
                 /\ UNCHANGED reviewed
                 /\ cause' = "evidence"

Review == /\ hb > 0 /\ decision > 0
          /\ mode' = "NORMAL" /\ reviewed' = TRUE
          /\ UNCHANGED <<hb, decision>>
          /\ cause' = "review"

Dec(n) == IF n = 0 THEN 0 ELSE n - 1
Tick == IF hb = 1 \/ decision = 1 THEN Fault("timeout")
        ELSE /\ hb' = Dec(hb) /\ decision' = Dec(decision)
             /\ UNCHANGED <<mode, reviewed>>
             /\ cause' = "tick"

Next == \/ Refresh(2, decision)
        \/ Refresh(hb, 3)
        \/ Review
        \/ Tick
        \/ Fault("invalid")
        \/ /\ mode' = "INIT" /\ hb' = 0 /\ decision' = 0
           /\ reviewed' = FALSE /\ cause' = "boot"

TypeOK == /\ mode \in {"INIT", "READY", "NORMAL", "SAFE_FALLBACK"}
          /\ hb \in 0..2 /\ decision \in 0..3 /\ reviewed \in BOOLEAN
Permitted == (mode = "NORMAL") => (hb > 0 /\ decision > 0 /\ reviewed)
NoImplicitReview == reviewed => mode = "NORMAL"
ResetSafe == (cause \in {"timeout", "invalid", "boot"}) =>
             (~reviewed /\ hb = 0 /\ decision = 0 /\ mode # "NORMAL")
NoAutoResume == [][(mode = "SAFE_FALLBACK" /\ mode' = "NORMAL") => cause' = "review"]_vars
Spec == Init /\ [][Next]_vars
=============================================================================

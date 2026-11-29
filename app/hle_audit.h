#pragma once

class PS2Runtime;

namespace kessen2
{
    // --selftest part 2: compare bound host handlers with the game's own copies (the audit set,
    // tools/py/make_audit_set.py). Returns the number of mismatching cases; -1 when the exe was
    // built without the audit set.
    int runHleAudit(PS2Runtime &rt);
}

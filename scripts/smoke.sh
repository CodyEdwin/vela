#!/bin/sh
# End-to-end smoke tests for the vela CLI. Run via `make smoke` or directly.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
VELA="${VELA:-$ROOT/bin/vela}"

if [ ! -x "$VELA" ]; then
    echo "smoke: $VELA not found; run 'make' first" >&2
    exit 1
fi

TMP="${TMPDIR:-/tmp}/vela-smoke.$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

fail() {
    echo "smoke: FAIL: $*" >&2
    exit 1
}

check_output() {
    file="$1"
    expected="$2"
    actual=$("$VELA" run "$file") || fail "run $file exited non-zero"
    if [ "$actual" != "$expected" ]; then
        echo "smoke: output mismatch for $file" >&2
        echo "--- expected ---" >&2
        printf '%s\n' "$expected" >&2
        echo "--- actual ---" >&2
        printf '%s\n' "$actual" >&2
        exit 1
    fi
    echo "ok: run $file"
}

# ---------------------------------------------------------------- examples
check_output "$ROOT/examples/hello.vela" "Hello, Vela!"

check_output "$ROOT/examples/fibonacci.vela" "$(printf '0\n1\n1\n2\n3\n5\n8\n13\n21\n34')"

check_output "$ROOT/examples/factorial.vela" \
    "$(printf '1\n1\n2\n6\n24\n120\n720\n5040\n40320\n362880\n3628800\n39916800\n479001600')"

tour_expected=$(cat <<'EOF'
Hello, Vela!
55
loops work
negative
zero
positive
false
true
999
55
EOF
)
check_output "$ROOT/examples/tour.vela" "$tour_expected"

lists_expected=$(cat <<'EOF'
squares: [1, 4, 9, 16, 25]
count = 5, sum = 55
first = 1, last = 25
updated: [100, 4, 9, 16, 25]
grid: [[1, 2, 9], [3, 40]]
EOF
)
check_output "$ROOT/examples/lists.vela" "$lists_expected"

loops_expected=$(cat <<'EOF'
0 1 2 3 4 
hello, Vela
hello, Java
hello, C++
1 2 3 
2 4 6 
3 6 9 
EOF
)
check_output "$ROOT/examples/loops.vela" "$loops_expected"

check_output "$ROOT/examples/fizzbuzz.vela" \
    "1
2
Fizz
4
Buzz
Fizz
7
8
Fizz
Buzz
11
Fizz
13
14
FizzBuzz"

classes_expected=$(cat <<'EOF'
counter = 15
point(1, 0) distance_squared=1
point(3, 4) distance_squared=25
point(-2, 1) distance_squared=5
P(3, 4)
EOF
)
check_output "$ROOT/examples/classes.vela" "$classes_expected"

shapes_expected=$(cat <<'EOF'
rect: area=6
square: area=16
rect: area=5
total area = 27
perimeter = 10
through interface: 6
EOF
)
check_output "$ROOT/examples/shapes.vela" "$shapes_expected"

inheritance_expected=$(cat <<'EOF'
Generic: ...
Rex: woof
Tiny: yip
Rex: woof (lab)
name=Rex breed=lab
EOF
)
check_output "$ROOT/examples/inheritance.vela" "$inheritance_expected"

enums_expected=$(cat <<'EOF'
Color.Green is green
planet = Planet.Earth
equal = true
Color.Red -> red
Color.Green -> green
Color.Blue -> blue
zero
one
minus one
many
Color.Red / Color.Blue / Color.Blue
fresh
EOF
)
check_output "$ROOT/examples/enums.vela" "$enums_expected"

records_expected=$(cat <<'EOF'
Point(1, 2)
p=Point(1, 2), x=1, y=2
true
true
false
Line(Point(1, 2), Point(3, 4))
line=Line(Point(1, 2), Point(3, 4))
true
true
point Point(0, 0)
point Point(1, 2)
point Point(3, 4)
Labeled(home, Point(1, 2))
Labeled(home, Point(1, 2))
true
EOF
)
check_output "$ROOT/examples/records.vela" "$records_expected"

visibility_expected=$(cat <<'EOF'
[ann] deposit 25; balance=125
[ann] deposit 75; balance=200
balance = 200
deposits = 2
owner = ann
EOF
)
check_output "$ROOT/examples/visibility.vela" "$visibility_expected"

null_safety_expected=$(cat <<'EOF'
true
missing
name=one (3)
long
short
empty
one
slot: empty
slot: a
slot: bob
Note(todo, null)
true
EOF
)
check_output "$ROOT/examples/null_safety.vela" "$null_safety_expected"

interface_inheritance_expected=$(cat <<'EOF'
box:3
named box
size 3
named label
box
plain
EOF
)
check_output "$ROOT/examples/interface_inheritance.vela" "$interface_inheritance_expected"

# -------------------------------------------------------- compile errors
cat > "$TMP/bad.vela" <<'EOF'
Void main() {
    Int x = "three";
    Int length = 1;
    println(lenght);
}
EOF

set +e
"$VELA" check "$TMP/bad.vela" > "$TMP/check.out" 2> "$TMP/check.err"
status=$?
set -e
[ "$status" -eq 1 ] || fail "check on bad.vela returned $status (expected 1)"
grep -q 'error\[T001\]: type mismatch' "$TMP/check.out" || fail "missing T001 in check output"
grep -q "did you mean 'length'?" "$TMP/check.out" || fail "missing suggestion in check output"
echo "ok: check reports type error and suggestion"

set +e
"$VELA" check --json "$TMP/bad.vela" > "$TMP/bad.json" 2> "$TMP/bad.json.err"
status=$?
set -e
[ "$status" -eq 1 ] || fail "check --json returned $status (expected 1)"
[ ! -s "$TMP/bad.json.err" ] || fail "check --json wrote to stderr"
grep -q '"ok":false' "$TMP/bad.json" || fail "json report missing ok:false"
grep -q '"code":"T001"' "$TMP/bad.json" || fail "json report missing T001"
grep -q '"code":"T002"' "$TMP/bad.json" || fail "json report missing T002"
echo "ok: check --json emits a machine-readable report"

set +e
"$VELA" run "$TMP/bad.vela" > "$TMP/run.out" 2> "$TMP/run.err"
status=$?
set -e
[ "$status" -eq 1 ] || fail "run on bad.vela returned $status (expected 1)"
[ ! -s "$TMP/run.out" ] || fail "run should not write program output on compile error"
grep -q 'error\[T001\]' "$TMP/run.err" || fail "run compile errors should go to stderr"
echo "ok: run sends compile errors to stderr"

# ------------------------------------------------------- missing semicolon
cat > "$TMP/semi.vela" <<'EOF'
Void main() {
    Int x = 1
}
EOF
set +e
"$VELA" run "$TMP/semi.vela" > "$TMP/semi.out" 2> "$TMP/semi.err"
status=$?
set -e
[ "$status" -eq 1 ] || fail "missing-semicolon program returned $status (expected 1)"
grep -q 'P006' "$TMP/semi.err" || fail "missing semicolon should report P006"
grep -q "expected ';' after statement" "$TMP/semi.err" || fail "semicolon error message missing"
echo "ok: missing semicolons are reported with a hint"

# --------------------------------------------------------- runtime errors
cat > "$TMP/div.vela" <<'EOF'
Int divide(Int a, Int b) {
    return a / b;
}

Void main() {
    println("before");
    println(divide(10, 0));
    println("after");
}
EOF

set +e
"$VELA" run "$TMP/div.vela" > "$TMP/div.out" 2> "$TMP/div.err"
status=$?
set -e
[ "$status" -eq 1 ] || fail "division by zero returned $status (expected 1)"
[ "$(cat "$TMP/div.out")" = "before" ] || fail "program output before runtime error was not preserved"
grep -q 'error\[R001\]: division by zero' "$TMP/div.err" || fail "missing R001 diagnostic"
grep -q 'at main (' "$TMP/div.err" || fail "missing stack trace note in runtime diagnostic"
echo "ok: runtime errors preserve output and carry stack traces"

set +e
"$VELA" run --json "$TMP/div.vela" > "$TMP/divj.out" 2> "$TMP/divj.err"
status=$?
set -e
[ "$status" -eq 1 ] || fail "run --json div.vela returned $status (expected 1)"
[ "$(cat "$TMP/divj.out")" = "before" ] || fail "run --json polluted stdout"
grep -q '"code":"R001"' "$TMP/divj.err" || fail "run --json missing R001 on stderr"
echo "ok: run --json keeps program stdout clean and writes diagnostics to stderr"

sealed_expected=$(cat <<'EOF'
9
pair(circle(5),rect(2x3))
group zero other(9)
EOF
)
check_output "$ROOT/examples/sealed_match.vela" "$sealed_expected"

defaults_expected=$(cat <<'EOF'
hello ann
hello ann!
hello pat / hello pat!
HI bob
HI bob!
explicit
EOF
)
check_output "$ROOT/examples/default_methods.vela" "$defaults_expected"

types_expected=$(cat <<'EOF'
true false true false
false
true
lab woof
true box
true false
true 3
dog:lab
other:m
EOF
)
check_output "$ROOT/examples/type_tests.vela" "$types_expected"

guards_expected=$(cat <<'EOF'
big-circle:12
circle:3
square:4
rect:2x5
high-urgent
high
low
huge:250
big:42
negative:-7
small:5
fallback checks=2 picks=1
zero checks=1 picks=1
other checks=1 picks=1
EOF
)
check_output "$ROOT/examples/pattern_guards.vela" "$guards_expected"

result_expected=$(cat <<'EOF'
Ok(12)
Err(ParseError.Negative)
ok:12
negative
Ok(9)
Err(ParseError.Negative)
Ok(60)
Err(ParseError.TooBig)
guarded-ok:12
true
Ok(7)
EOF
)
check_output "$ROOT/examples/result.vela" "$result_expected"

closures_expected=$(cat <<'EOF'
15
11
12
12
42
115
15
16
false
30
done
EOF
)
check_output "$ROOT/examples/closures.vela" "$closures_expected"

# ------------------------------------------------------------ test blocks
tests_expected=$(cat <<'EOF'
ok addition works
ok closures capture values
ok result patterns work
3 tests, 3 passed, 0 failed
EOF
)
actual=$("$VELA" test "$ROOT/examples/test_blocks.vela") || fail "vela test example failed"
[ "$actual" = "$tests_expected" ] || fail "unexpected vela test output"
tests_json=$("$VELA" test --json "$ROOT/examples/test_blocks.vela") || fail "vela test --json failed"
printf '%s\n' "$tests_json" | grep -q '"ok":true,"passed":3,"failed":0' || fail "unexpected test JSON output"
echo "ok: vela test runs passing test blocks and emits JSON"

cat > "$TMP/failing_tests.vela" <<'EOF'
test "passes first" {
    assert(true);
}

test "fails second" {
    println("test output before failure");
    assert(1 == 2);
}
EOF
set +e
"$VELA" test "$TMP/failing_tests.vela" > "$TMP/test_fail.out" 2> "$TMP/test_fail.err"
status=$?
set -e
[ "$status" -eq 1 ] || fail "failing vela test returned $status (expected 1)"
grep -q '^ok passes first$' "$TMP/test_fail.out" || fail "missing passing test line"
grep -q '^FAIL fails second$' "$TMP/test_fail.out" || fail "missing failing test line"
grep -q '^2 tests, 1 passed, 1 failed$' "$TMP/test_fail.out" || fail "missing test summary"
grep -q 'error\[R005\]' "$TMP/test_fail.err" || fail "missing failing test diagnostic"
grep -q 'test output before failure' "$TMP/test_fail.err" || fail "missing captured test output"
fail_json=$("$VELA" test --json "$TMP/failing_tests.vela" || true)
printf '%s\n' "$fail_json" | grep -q '"status":"fail","error":{"code":"R005","message":"assertion failed"}' || fail "unexpected failing test JSON"
echo "ok: vela test reports failures, captures output, and exits 1"

printf 'Void main() {}\n' > "$TMP/no_tests.vela"
no_tests=$("$VELA" test "$TMP/no_tests.vela") || fail "vela test no-tests failed"
[ "$no_tests" = "no tests found" ] || fail "unexpected no-tests output"

"$VELA" build --library "$ROOT/examples/test_blocks.vela" -o "$TMP/test_blocks.vpk" > /dev/null \
    || fail "test block library build failed"
vpk_tests=$("$VELA" test "$TMP/test_blocks.vpk") || fail "vela test .vpk failed"
[ "$vpk_tests" = "$tests_expected" ] || fail "unexpected vela test .vpk output"
echo "ok: vela test handles no tests and .vpk archives"

# ----------------------------------------------------------- standard library
stdlib_expected=$(cat <<'EOF'
5 3 7 10 0 -1 6 12 1024
Ok(5)
Err(division by zero)
Ok(81)
Err(negative exponent)
[1, 2, 3, 4, 5] 15 Ok(1) Ok(5) 3 false [5, 4, 3, 2, 1]
Err(empty list)
Err(empty list)
a, b, c
ababab
[x]
assertions passed
EOF
)
actual=$("$VELA" run "$ROOT/examples/stdlib.vela") || fail "run stdlib example failed"
[ "$actual" = "$stdlib_expected" ] || fail "unexpected stdlib example output"
stdlib_test_expected=$(cat <<'EOF'
ok stdlib helpers
1 test, 1 passed, 0 failed
EOF
)
actual=$("$VELA" test "$ROOT/examples/stdlib.vela") || fail "vela test stdlib example failed"
[ "$actual" = "$stdlib_test_expected" ] || fail "unexpected stdlib test output"
"$VELA" build "$ROOT/examples/stdlib.vela" -o "$TMP/stdlib.vpk" > /dev/null \
    || fail "stdlib example .vpk build failed"
actual=$("$VELA" run "$TMP/stdlib.vpk") || fail "run stdlib .vpk failed"
[ "$actual" = "$stdlib_expected" ] || fail "unexpected stdlib .vpk output"
actual=$("$VELA" test "$TMP/stdlib.vpk") || fail "test stdlib .vpk failed"
[ "$actual" = "$stdlib_test_expected" ] || fail "unexpected stdlib .vpk test output"
echo "ok: standard library modules resolve, run, test, and package into .vpk"

# ------------------------------------------------------------- JSON AST
"$VELA" ast "$ROOT/examples/ast.vela" > "$TMP/ast.json" || fail "vela ast example failed"
grep -q '"kind": "Program"' "$TMP/ast.json" || fail "AST missing Program kind"
grep -q '"kind": "InterfaceDecl"' "$TMP/ast.json" || fail "AST missing interface"
grep -q '"name": "describe"' "$TMP/ast.json" || fail "AST missing describe function"
grep -q '"kind": "LambdaExpr"' "$TMP/ast.json" || fail "AST missing lambda expression"
grep -q '"patternKind": "ResultOk"' "$TMP/ast.json" || fail "AST missing result pattern"
grep -q '"kind": "TestDecl"' "$TMP/ast.json" || fail "AST missing test declaration"
cat > "$TMP/bad_ast.vela" <<'EOF'
Void main( {
EOF
set +e
"$VELA" ast "$TMP/bad_ast.vela" > "$TMP/bad_ast.out" 2> "$TMP/bad_ast.err"
status=$?
set -e
[ "$status" -eq 1 ] || fail "vela ast syntax error returned $status (expected 1)"
grep -q 'error\[P' "$TMP/bad_ast.err" || fail "vela ast syntax error missing diagnostic"
set +e
"$VELA" ast --json "$TMP/bad_ast.vela" > "$TMP/bad_ast_json.out" 2> "$TMP/bad_ast_json.err"
status=$?
set -e
[ "$status" -eq 1 ] || fail "vela ast --json syntax error returned $status (expected 1)"
grep -q '"ok":false' "$TMP/bad_ast_json.err" || fail "vela ast --json error missing JSON report"
set +e
"$VELA" ast "$TMP/does-not-exist.vela" > "$TMP/ast_missing.out" 2> "$TMP/ast_missing.err"
status=$?
set -e
[ "$status" -eq 2 ] || fail "vela ast missing file returned $status (expected 2)"
grep -q 'cannot read' "$TMP/ast_missing.err" || fail "vela ast missing file message not found"
set +e
"$VELA" ast "$TMP/test_blocks.vpk" > "$TMP/ast_vpk.out" 2> "$TMP/ast_vpk.err"
status=$?
set -e
[ "$status" -eq 2 ] || fail "vela ast .vpk returned $status (expected 2)"
grep -q 'expects a .vela source file' "$TMP/ast_vpk.err" || fail "vela ast .vpk error message not found"
echo "ok: vela ast emits JSON and reports syntax/IO errors"

# -------------------------------------------------------- generic functions
generics_expected=$(cat <<'EOF'
42
text
true
a
[3, 3, 3, 3]
[ab, ab, ab]
Ok(9)
Ok(yes)
dog:lab
12
yo!
7
EOF
)
actual=$("$VELA" run "$ROOT/examples/generics.vela") || fail "run generics example failed"
[ "$actual" = "$generics_expected" ] || fail "unexpected generics example output"
generics_test_expected=$(cat <<'EOF'
ok generic helper functions
1 test, 1 passed, 0 failed
EOF
)
actual=$("$VELA" test "$ROOT/examples/generics.vela") || fail "vela test generics example failed"
[ "$actual" = "$generics_test_expected" ] || fail "unexpected generics test output"
echo "ok: generic functions infer, monomorphize, run, and test"

# ------------------------------------------------- packages and .vpk archives
mkdir -p "$TMP/proj/src/com/example/util" "$TMP/proj/src/com/example/app"
cat > "$TMP/proj/vela.toml" <<'EOF'
[package]
name = "com.example.app"
version = "1.2.3"

[build]
main = "src/com/example/app/Main.vela"
source = "src"
output = "app.vpk"
EOF
cat > "$TMP/proj/src/com/example/util/Tools.vela" <<'EOF'
package com.example.util;

public Int triple(Int n) {
    return n * 3;
}

public enum Level {
    Low,
    High,
}
EOF
cat > "$TMP/proj/src/com/example/app/Extra.vela" <<'EOF'
package com.example.app;

class Info {
    String name() { return "app"; }
}
EOF
cat > "$TMP/proj/src/com/example/app/Main.vela" <<'EOF'
package com.example.app;

import com.example.util.triple;
import com.example.util.Level;

Void main() {
    Info info = Info();
    println("{info.name()}: {triple(14)}");
    println(Level.High);
}
EOF
(cd "$TMP/proj" && "$VELA" build > "$TMP/build.out") || fail "vela build project failed"
grep -q '^built app.vpk$' "$TMP/build.out" || fail "unexpected build output"
pkg_expected=$(cat <<'EOF'
app: 42
com.example.util.Level.High
EOF
)
actual=$("$VELA" run "$TMP/proj/app.vpk") || fail "run app.vpk failed"
[ "$actual" = "$pkg_expected" ] || fail "unexpected .vpk program output"
"$VELA" check "$TMP/proj/app.vpk" || fail "check app.vpk failed"
"$VELA" list "$TMP/proj/app.vpk" > "$TMP/list.out" || fail "list app.vpk failed"
grep -q '^META-INF/MANIFEST.MF$' "$TMP/list.out" || fail "list missing manifest entry"
grep -q '^META-INF/vela/program.velc$' "$TMP/list.out" || fail "list missing bytecode entry"
grep -q '^sources/com/example/app/Main.vela$' "$TMP/list.out" || fail "list missing source entry"
echo "ok: package project builds, lists, checks, and runs from .vpk"

"$VELA" build --library "$TMP/proj/src/com/example/util/Tools.vela" -o "$TMP/util.vpk" > /dev/null \
    || fail "library build failed"
cat > "$TMP/consumer.vela" <<'EOF'
import com.example.util.triple;
import com.example.util.Level;

Void main() {
    println(triple(7));
    println(Level.Low);
}
EOF
actual=$("$VELA" run -cp "$TMP/util.vpk" "$TMP/consumer.vela") || fail "classpath vpk run failed"
expected=$(printf '21\ncom.example.util.Level.Low')
[ "$actual" = "$expected" ] || fail "unexpected classpath .vpk output"
echo "ok: .vpk archives work as classpath libraries"

# --------------------------------------------------------------------- REPL
cat > "$TMP/repl_basic.in" <<'EOF'
"a {"("}"
1 + 2
"hi"
println("statement");
println("commented"); // trailing comment
Int add(Int a, Int b) {
    return a + b;
}
add(20, 22)
1 +
  2
T identity<T>(T value) {
    return value;
}
identity(9)
identity("gen")
import std.math.*;
abs(-7)
gcd(18, 12)
class Box(final Int value) {
    Int doubled() {
        return value * 2;
    }
}
Int doubledBox(Int value) {
    Box b = Box(value);
    return b.doubled();
}
doubledBox(6)
Box? maybeBox(Int value)
{
    return Box(value);
}
Int boxValue(Box? box) {
    Box b = box!;
    return b.value;
}
boxValue(maybeBox(4))
record Pair(Int a, Bool b);
Pair(3, true)
enum Color { Red, Green }
Color.Green
match (Color.Green)
{
    Color.Red => 1,
    Color.Green => 2
}
interface Named {
    String label();
}
class Dog(final String name) implements Named {
    String label() { return "dog:" + name; }
}
String dogLabel(String name) {
    Named n = Dog(name);
    return n.label();
}
dogLabel("rex")
Int test(Int x) {
    return x + 10;
}
test(5)
test "repl smoke" {
    assert(identity(4) == 4);
}
identity(true)
:quit
999
EOF
actual=$("$VELA" repl < "$TMP/repl_basic.in" 2> "$TMP/repl_basic.err") \
    || fail "vela repl basic script failed"
repl_basic_expected=$(cat <<'EOF'
a (
3
hi
statement
commented
42
3
9
gen
7
6
12
4
Pair(3, true)
Color.Green
2
dog:rex
15
true
EOF
)
[ "$actual" = "$repl_basic_expected" ] || fail "unexpected vela repl basic output"
[ ! -s "$TMP/repl_basic.err" ] || fail "vela repl basic script wrote diagnostics to stderr"
printf '%s\n' "$actual" | grep -q 'vela>' && fail "piped repl output contains an interactive prompt"
echo "ok: vela repl evaluates expressions, statements, declarations, generics, and stdlib"

cat > "$TMP/repl_errors.in" <<'EOF'
Int good(Int x) {
    return x * 2;
}
good(5)
Int bad() {
    return "no";
}
class Broken {
    Int
}
good(6)
Int total = good(3) + 1; println(total);
total
package foo.bar;
Void main() {
}
1 / 0
good(7)
:reset
good(8)
:exit
999
EOF
actual=$("$VELA" repl < "$TMP/repl_errors.in" > "$TMP/repl_errors.out" 2> "$TMP/repl_errors.err") \
    || fail "vela repl error-recovery script exited non-zero"
repl_errors_expected=$(cat <<'EOF'
10
12
7
14
session reset
EOF
)
[ "$(cat "$TMP/repl_errors.out")" = "$repl_errors_expected" ] \
    || fail "unexpected vela repl error-recovery output"
grep -q 'error\[T008\]: cannot return a value' "$TMP/repl_errors.err" \
    || fail "repl did not report invalid declaration type error"
grep -q -- '--> <repl>:' "$TMP/repl_errors.err" \
    || fail "repl diagnostics should use <repl> source name"
grep -q 'error\[P001\]' "$TMP/repl_errors.err" \
    || fail "repl did not report malformed declaration parse error"
grep -q "undefined variable 'total'" "$TMP/repl_errors.err" \
    || fail "repl statement locals should not persist between inputs"
grep -q 'package declarations are not supported' "$TMP/repl_errors.err" \
    || fail "repl did not reject package declarations"
grep -q "defining 'main' is not supported" "$TMP/repl_errors.err" \
    || fail "repl did not reject main definitions"
grep -q 'error\[R001\]: division by zero' "$TMP/repl_errors.err" \
    || fail "repl did not report runtime error"
grep -q "undefined function 'good'" "$TMP/repl_errors.err" \
    || fail "repl :reset did not clear declarations"
echo "ok: vela repl recovers from compile/runtime errors and resets declarations"

help_out=$("$VELA" repl <<'EOF'
:help
:exit
EOF
) || fail "vela repl help failed"
printf '%s\n' "$help_out" | grep -q ':reset' || fail "repl help missing :reset"
printf '%s\n' "$help_out" | grep -q ':quit' || fail "repl help missing :quit"
echo "ok: vela repl provides :help, :reset, :quit, and :exit"

cp_repl_out=$("$VELA" repl -cp "$TMP/util.vpk" <<'EOF'
import com.example.util.triple;
triple(8)
EOF
) || fail "vela repl -cp failed"
[ "$cp_repl_out" = "24" ] || fail "vela repl did not forward -cp classpath"
echo "ok: vela repl forwards -cp classpath entries"

set +e
"$VELA" repl --json < /dev/null > "$TMP/repl_json.out" 2> "$TMP/repl_json.err"
status=$?
set -e
[ "$status" -eq 2 ] || fail "vela repl --json returned $status (expected 2)"
grep -q "'--json'" "$TMP/repl_json.err" || fail "vela repl --json error message not found"
set +e
"$VELA" repl extra.vela < /dev/null > "$TMP/repl_arg.out" 2> "$TMP/repl_arg.err"
status=$?
set -e
[ "$status" -eq 2 ] || fail "vela repl with an argument returned $status (expected 2)"
grep -q 'does not accept arguments' "$TMP/repl_arg.err" \
    || fail "vela repl extra-argument error message not found"
set +e
"$VELA" repl --library < /dev/null > "$TMP/repl_lib.out" 2> "$TMP/repl_lib.err"
status=$?
set -e
[ "$status" -eq 2 ] || fail "vela repl --library returned $status (expected 2)"
grep -q "does not accept '--library'" "$TMP/repl_lib.err" \
    || fail "vela repl --library error message not found"
set +e
"$VELA" repl -o out.vpk < /dev/null > "$TMP/repl_out.out" 2> "$TMP/repl_out.err"
status=$?
set -e
[ "$status" -eq 2 ] || fail "vela repl -o returned $status (expected 2)"
grep -q "does not accept '--library' or '-o/--output'" "$TMP/repl_out.err" \
    || fail "vela repl -o error message not found"
echo "ok: vela repl rejects --json, --library, -o, and extra arguments with usage errors"

if script -qec true /dev/null >/dev/null 2>&1; then
    printf '1 + 2\n:quit\n' | script -qec "$VELA repl" /dev/null > "$TMP/repl_tty.out" 2>/dev/null \
        || fail "vela repl under a pseudo-terminal failed"
    grep -q 'Vela .* REPL' "$TMP/repl_tty.out" || fail "interactive repl missing banner"
    grep -q 'vela> ' "$TMP/repl_tty.out" || fail "interactive repl missing prompt"
    echo "ok: vela repl shows banner and prompts only in interactive mode"
fi

# ----------------------------------------------------------- CLI plumbing
"$VELA" version > "$TMP/version.out" || fail "vela version failed"
grep -q '^vela 0\.22\.0-dev' "$TMP/version.out" || fail "unexpected version output"
"$VELA" help > "$TMP/help.out" || fail "vela help failed"
grep -q '^Usage:' "$TMP/help.out" || fail "help output missing Usage"

set +e
"$VELA" run "$TMP/does-not-exist.vela" > "$TMP/missing.out" 2> "$TMP/missing.err"
status=$?
set -e
[ "$status" -eq 2 ] || fail "missing file returned $status (expected 2)"
grep -q 'cannot read' "$TMP/missing.err" || fail "missing file error message not found"
echo "ok: CLI version, help, and I/O errors"

echo "smoke: all checks passed"

# YVPL Language Reference

This document describes the complete syntax, semantics, and built-ins of **YVPL** (Value-Driven Paradigm Language) as implemented by **YVPLC**.

For the conceptual background and architectural pillars behind the language, see [Value-Driven Paradigm Specification](value_driven_paradigm_specification.md).

---

## 1. Lexical Structure

### 1.1 Comments
YVPL uses C++-style comments:
```c
// Single-line comment

/* Multi-line
   block comment */
```

### 1.2 Identifiers & Keywords
Identifiers match `[a-zA-Z_][a-zA-Z0-9_]*`.

**Reserved Keywords:**
```text
const   fixed   in      inout   take    as
public  protected  private
before  after   base    stmt
if      else    while   for     break   continue  return
true    false   none
```

**Built-in Root Primitives (predefined `const` identifiers):**
- **Scalar:** `int`, `long`, `char`, `double`, `bool`, `cstr`
- **Structural:** `object`, `array`, `func`, `stmt`
- **Unit / Empty:** `none` *(3rd category: neither `scalar` nor `structural`; implicit return value of functions with no `return expr;`)*
- **Optional Owned Value:** `Type?` *(stack `{ bool has; T val; }` for scalars; owned nullable heap `T*` with RAII deep-copy & `take` move for objects / recursive types like `Node? next`)*
- **Generic Constraints (compile-time only):** `scalar`, `structural` (plus compiler semantic `typeof(expr)`)

### 1.3 Literals
| Kind | Examples | C11 Type |
| :--- | :--- | :--- |
| Integer | `0`, `42`, `0xFF`, `0X1A` | `int32_t` |
| Long | `100L`, `0x1000l` | `int64_t` |
| Double | `3.14`, `0.5`, `1e6`, `2.5e-3` | `double` |
| Char | `'a'`, `'\n'`, `'\t'`, `'\\'`, `'\''`, `'\0'` | `char` |
| Bool | `true`, `false` | `bool` |
| String | `"Hello\n"`, `"a\tb"`, `"quote: \""` | `const char*` |
| Array | `[10, 20, 30]` | Tier 1 static `array` |

Supported escape sequences in strings and chars: `\n`, `\t`, `\r`, `\\`, `\"`, `\'`, `\0`.

---

## 2. Declarations, `const`, & `fixed`

Every declaration in YVPL follows the uniform **clone-and-patch** form:

```c
[const | fixed]* Prototype name;
[const | fixed]* Prototype name = initializer;
```

Or with left-to-right prototype composition:

```c
[const | fixed]* (ProtoA, ProtoB, ...) name [= initializer];
```

- **Plain clone (`Prototype name;`):** Clones `Prototype` with its exact layout, slots, and values.
  - Works for aliasing root primitives: `const func fn;`, `const object obj;`
  - For `const`, `fixed`, or top-level prototypes, initializes from compile-time defaults: `Pos p;`, `IntVec nums;`, `MaxHP hp;`
  - For mutable local objects, clones the source object's **current runtime value** (`object a = { int x: 5 }; a.x = 99; a b;` gives `b.x == 99`)
- **`const`:** Prevents mutation after initialization (works for both compile-time and runtime values). Disallows reassignment, `++`/`--`, and passing to `inout`.
- **`fixed`:** Compiler contract guaranteeing **Tier 1 (compile-time)** resolution. Compilation fails if a runtime dependency, impure call (`readInput`, `print`), or dynamic structural mutation would force a Tier 2/3 fallback.

### Atomic Scalar Rule
Scalar primitives (`int`, `long`, `char`, `double`, `bool`) can be cloned with a default value, but **cannot** be structurally patched with `{ ... }`:

```c
const int MaxHP = 100;   // Valid: scalar clone with default 100
MaxHP hp;                // Valid: hp starts at 100

int Bad = { int x : 1 }; // Compile Error: scalar primitive is atomic
```

---

## 3. Operators & Precedence

From highest to lowest precedence (matching C++):

| Precedence | Category | Operators |
| :---: | :--- | :--- |
| 1 | Postfix | `f(...)`, `a[i]`, `a.b`, `a.[expr]`, `x++`, `x--` |
| 2 | Unary / Cast / Move | `-x`, `+x`, `!x`, `~x`, `++x`, `--x`, `(scalar)x`, `take x` |
| 3 | Explicit Projection | `x as BaseProto` |
| 4 | Multiplicative | `*`, `/`, `%` |
| 5 | Additive | `+`, `-` |
| 6 | Shift | `<<`, `>>` |
| 7 | Relational | `<`, `<=`, `>`, `>=` |
| 8 | Equality | `==`, `!=` |
| 9 | Bitwise AND | `&` |
| 10 | Bitwise XOR | `^` |
| 11 | Bitwise OR | `\|` |
| 12 | Logical AND | `&&` |
| 13 | Logical OR | `\|\|` |
| 14 | Ternary | `cond ? expr1 : expr2` |
| 15 | Assignment | `=`, `+=`, `-=`, `*=`, `/=`, `%=`, `&=`, `\|=`, `^=`, `<<=`, `>>=` |

### C-Style Scalar Casts
```c
int dmg = (int)(target.armor * 0.5);
double ratio = (double)hits / (double)total;
```

---

## 4. Control Flow

```c
// Conditionals
if (x > 0) {
    print("positive");
} else if (x == 0) {
    print("zero");
} else {
    print("negative");
}

// While loop
while (n > 0) {
    --n;
}

// C-style For loop
for (int i = 0; i < 10; ++i) {
    if (i == 5) { continue; }
    if (i == 8) { break; }
}

// Runtime For-In loop (arrays, array literals, and containers with `size()` + `at()`/`get()`/`operator[]`)
for (v in [10, 20, 30]) { sum += v; }
for (inout x in nums)   { x *= 2; }      // in-place mutable iteration over mutable arrays
for (x in vec)          { total += x; }  // works on Vector, String, Deque, or custom containers

// Compile-time For-In loop (metaprogramming over object fields)
for (field in Template.fields) {
    // field.name is the compile-time field name string
}

// Return
return value;
return;
```

---

## 5. Objects, Patching, Composition, & Methods

### 5.1 Defining an Object
Fields are comma-separated inside `{ ... }` (trailing comma optional). Initializers accept either `:` or `=`.

```c
object Pos = {
    int x : 5,
    int y : 6
};
```

### 5.2 Cloning, Overlay Patching, & Value Initialization
- **Structural patch** (adds/re-types fields or removes fields) creates a derived prototype:
  ```c
  Pos Pos3D = {
      int y : 10,  // overrides default of y
      int z : 0    // appends z
  };
  ```
- **Value initialization** (overrides existing fields without repeating types):
  ```c
  Pos3D point = { x: 3, y: 4, z: 9 };
  ```
- **Inline / anonymous object expression:**
  ```c
  return object { int a : 1, int b : 2 };
  print(object { "val=", x = 5 }); // `:` names a field; `=` is a positional assignment expression
  ```

### 5.3 Field Removal (`-field`) & Access Control (`public:` / `protected:` / `private:`)
Objects are **public by default**. Use C++-style `private:`, `protected:`, and `public:` sections inside `object { ... }` to control visibility at compile time with zero runtime overhead:

```c
const object BankAccount = {
    int id : 1,       // public by default

private:
    int balance : 0,  // accessible only by BankAccount's own methods

protected:
    int auditCount : 0, // accessible & patchable by derived prototypes, hidden from outside callers

public:
    const func deposit = (inout self, int amt) { self.balance += amt; },
    const func getBalance = (in self) { return self.balance; }
};
```

- **`private:`**: Only the declaring prototype's own methods can access it. External code and derived prototypes cannot read, mutate, initialize, override, or remove (`-field`) it.
- **`protected:`**: Hidden from external callers, but derived prototypes can read/write it in their methods and override/patch it when cloning.
- **Reflection (`for (f in obj.fields)`)**: External reflection only visits `public` fields.

```c
Pos Pos1D = {
    -y
};
```

### 5.4 Left-to-Right Composition
Later prototypes (and the local patch body) override earlier ones on field name collisions:
```c
object Velocity = { int vx : 0, int vy : 0 };

(Pos, Velocity) Particle = {
    int mass : 1
};
```

### 5.5 Methods (`const func` vs. `func`)
When a method's first parameter is `self`, `obj.method(args)` desugars to passing `obj` as `self`:
- **`const func` field:** Zero bytes stored in the object struct; compiled as a direct static function with `self` as `OwnerObj+` (so derived/composed objects inherit the method with zero overhead).
- **Mutable `func` field:** Stored as a function pointer inside each instance, swappable at runtime.

```c
object Counter = {
    int count : 0,

    // Zero-byte static method
    const func inc = (inout self) {
        ++self.count;
    },

    // Per-instance swappable method
    func onReset = (in self) {
        body: print("Reset: ", self.count);
    }
};

Counter c;
c.inc();
c.onReset = customReset;
c.onReset();
```

### 5.6 Operator Overloading (C++-Style)
Objects can overload operators by defining zero-byte `const func operator<op>` fields:

- **Assignment & Literal Init:** `operator=`, `operator+=`, `operator-=`, `operator*=`, `operator/=`
- **Arithmetic & Comparison:** `operator+`, `operator-`, `operator*`, `operator/`, `operator%`, `operator==`, `operator!=`, `operator<`, `operator<=`, `operator>`, `operator>=`
- **Indexing:** `operator[]` (read) and `operator[]=` (write)

```c
String s = "Hello";    // calls String.operator=(&s, "Hello")
s += " YVPL";          // calls String.operator+=(&s, " YVPL")
s[0] = 'h';            // calls String.operator[]=(&s, 0, 'h')
char c = s[0];         // calls String.operator[](&s, 0)
```

---

## 6. Arrays & Generic Containers

### 6.1 Tier 1 Static Arrays
When `len` is a positive compile-time constant (`len > 0`), the array lowers to a flat stack array (`T[N]`) with value-copy semantics:
```c
const array Int3 = { type: int, len: 3 };
Int3 tri = [10, 20, 30];
int first = tri[0];
```

### 6.2 Tier 3 Runtime-Sized Arrays
When `len` is runtime-dependent (or `0`), the array lowers to an owned heap block (`YvplArray { ptr, len, elem_size }`). It deep-copies on assignment, moves in $O(1)$ with `take`, and is automatically freed at scope exit:
```c
int n = readInput();
array buf = { type: int, len: n };
buf[0] = 42;
```

### 6.3 Generic Containers (Functions Returning `object`)
Plain functions taking an untyped parameter (`in T`) can return an `object { ... }` specialized at compile time:
```c
const func Box = (in T) {
    return object {
        T value : 0,
        const func set = (inout self, T v) {
            self.value = take v;
        }
    };
};

fixed const object IntBox = Box(int);
IntBox b = {};
b.set(99);
```

---

## 7. Functions, Slots, Hooks, & `base;`

### 7.1 Base Function Declaration
Parameters support optional passing modes (`in`, `inout`, `take`), optional `Type+` structural matching, and optional default values (`type name : default`).

Function bodies may be **unlabeled** (implicitly placed in slot `body`) or divided into **labeled statement slots**:

```c
func Attack = (int dmg : 10) {
    setup:  int total = dmg;
    scale:  total = total * 1;
    finish: return total;
};
```

A slot label owns **every statement until the next slot label or `}`** — no braces are needed for multi-statement slots:

```c
func Attack = (int dmg : 10) {
    setup:
        int base_dmg = dmg;
        int total = base_dmg * 1;
    scale:
        total = total * 1;
    finish:
        return total;
};
```

Braces `{ ... }` inside a slot or hook **always** create a normal lexical block scope (`BlockStmt`): variables declared inside `{ ... }` do not leak to subsequent slots and are cleaned up deterministically at `}`.

### 7.2 Slot Overrides & `base;`
Cloning a function lets you add/override defaulted parameters and replace specific slots. Inside an overridden slot, `base;` splices in the parent prototype's original slot statements:

```c
Attack CritAttack = (int mult : 2) {
    scale:
        total = total * mult;
};

Attack ArmoredAttack = (int armor : 3) {
    scale:
        base;
        total = total - armor;
};
```

### 7.3 Aspect Hooks (`before` / `after`)
Inject statements before or after an existing slot without replacing it (all function bodies and slot patches use `(...) { ... }`). Wrap a hook body in `{ ... }` whenever you want temporary hook-local variables isolated from the surrounding function:

```c
Attack DebugAttack = () {
    after  setup:  assert(total >= 0);
    before finish: {
        int snapshot = total; // scoped to this hook; cannot collide with other slots
        print(object { snapshot });
    }
};
```

### 7.4 Parameter Specialization
Clone a function while overriding only default parameter values:
```c
Attack HeavyHit = (int dmg : 50) {};
```

### 7.5 Unified `<BaseValue> <Patch>` & Runtime Function Patching (Tier 2/3)
Reassignment (`=`) always performs a **full replacement**. To clone and patch an existing variable (object, function, or array), write `<BaseValue> <Patch>`:

```c
// Objects
p = p { int z : 42 };                         // clone `p` and append `z`
p = p { -y };                                 // clone `p` and tombstone `y`
p = Pos { x: 0, y: 0 };                       // replace with fresh `Pos`

// Functions
Attack f;
f = CritAttack;                               // replace with CritAttack
f = f () { scale: total = total * 3; };       // clone `f` and override `scale`
f = func (int dmg : 10) { return dmg + 1; };  // replace with brand-new function

// Arrays
buf = buf { len: 10 };                        // clone `buf`'s `type` with new `len`
buf = array { type: int, len: 10 };           // replace with fresh array
```

---

## 8. Metaprogramming (`stmt` & Field Reflection)

Statements are first-class values created with `stmt { ... }`. Inside compile-time functions:
- `Template.fields` iterates over an object's data fields (`for (field in Template.fields)`).
- `field.name` evaluates to the field's string name.
- `target.[field.name]` splices a string expression into a static member access (`target.x`, `target.y`, `target.z`).
- `Fn.slotName.append(stmt { ... })` appends synthesized statements to a function's slot.

```c
func buildReset = (object Template) {
    func ResetFn = (inout Template target) {
        body: {}
    };

    for (field in Template.fields) {
        ResetFn.body.append(stmt { target.[field.name] = 0; });
    }
    return ResetFn;
};

fixed func resetPos3D = buildReset(Pos3D);
```

---

## 9. Ownership, Passing Modes, & Polymorphism

### 9.1 Parameter Passing Modes
| Mode | Meaning | Mutation | Aliasing |
| :--- | :--- | :--- | :--- |
| `in` *(default)* | Read-only borrow | Forbidden | Allowed |
| `inout` | Exclusive mutable borrow | Allowed in place | **Forbidden** (Law of Exclusivity) |
| `take` | Ownership transfer (move) | Owned by callee | Consumes source |

**Law of Exclusivity:** Passing the same root variable to two `inout` parameters (e.g. `swap(p, p)`) or to both `inout` and another parameter is a compile-time error.

### 9.2 Explicit Projection (`as`) vs. Structural Matching (`Type+`)
Implicit object slicing (passing `Pos3D` where exact `Pos` is expected) is a **compile-time error**.

- **Explicit projection (`as`):** Copies only the target prototype's fields:
  ```c
  Pos mapMarker = player as Pos;
  ```
- **Structural matching (`Type+`):** Accepts `Type` or any derived/composed object containing `Type`'s fields with zero copies (via prefix/subobject pointer offset). Whole-object reassignment (`p = { ... }`) on a `Type+` parameter is forbidden to prevent half-slicing:
  ```c
  func shiftX = (inout Pos+ p, int dx) {
      p.x = p.x + dx;
  };
  ```

---

## 10. Dynamic Objects (Tier 3 Runtime)

When a local object variable is structurally extended/narrowed or conditionally moved (`take`) inside a runtime branch (`if`/`while`/`for`), the compiler automatically promotes it to a `YvplDynObj` backed by the **Interned Shape Transition Graph** (64-byte Small-Buffer Optimization + tombstones for `-field`):

```c
Pos p;
if (readInput() == 1) {
    p = p { int z : 42 };    // dynamically appends 'z'
    p = p { -y };            // dynamically tombstones 'y'
}

object a = { int x : 5 };
if (readInput() == 1) {
    a b = take a;            // O(1) move clears `a`'s shape at runtime if branch executes
}
```

Outside conditional branches, `take` stays **Tier 1 static** with zero runtime overhead: it zeroes the moved-from variable in $O(1)$ and reverts its static type to its declared parent prototype at compile time.

---

## 11. `#include` & Standard Library (`stdlib/`)

YVPL supports C++-style `#include` directives with automatic include-once guards:

```c
#include <std.yvpl>         // Include the entire standard library
#include <vector.yvpl>      // Include a single stdlib module
#include "my_helpers.yvpl"  // Include a file relative to the current file
```

- Angle-bracket includes (`<...>`) search `stdlib/` (or `--std <dir>`) and `-I <dir>` paths.
- Quoted includes (`"..."`) search relative to the current file first, then `-I <dir>` and `stdlib/`.
- Canonical-path deduplication prevents duplicate declarations and `#include` cycles.

### Standard Library Modules

| Header | Exports |
| :--- | :--- |
| `<io.yvpl>` | Generic `write(scalar v)` (via `typeof(v)`), `println()`, pure-YVPL `print(object args)` (`print(object { "HP=", hp })`), `printObj(object o)`, generic `read(in T)`, `readInput()`, `assert(cond)` |
| `<math.yvpl>` | `PI`, `E`, generic `scalar` `abs`, `min`, `max`, `clamp`, plus `gcd`, `lcm`, `sqrt`, `pow`, `floor`, `ceil`, `round`, `sin`, `cos`, `log` |
| `<string.yvpl>` | `String` (`pushChar`, `popChar`, `appendCstr`, `append`, `setCstr`, `at`, `set`, `size`, `empty`, `clear`, `equals`, `equalsCstr`, `findChar`, `reverse`, `println`) |
| `<pair.yvpl>` | `Pair(A, B)`, `Optional(T)` (backed by native `T?` + `none`) |
| `<vector.yvpl>` | `Vector(T)` (`push`, `pop`, `get`, `set`, `front`, `back`, `contains`, `reserve`, `size`, `empty`, `clear`) |
| `<stack.yvpl>` | `Stack(T)` (`push`, `pop`, `top`, `size`, `empty`, `clear`) |
| `<queue.yvpl>` | `Queue(T)` (`push`, `pop`, `front`, `back`, `size`, `empty`, `clear`) |
| `<deque.yvpl>` | `Deque(T)` (`pushFront`, `pushBack`, `popFront`, `popBack`, `front`, `back`, `get`, `size`, `empty`, `clear`) |
| `<linked_list.yvpl>` | `LinkedList(T)` (`pushFront`, `pushBack`, `popFront`, `get`, `size`, `empty`, `clear`) |
| `<priority_queue.yvpl>` | `PriorityQueue(T)` (max-heap) & `MinPriorityQueue(T)` (min-heap) (`push`, `pop`, `top`, `size`, `empty`, `clear`) |
| `<hash_map.yvpl>` | `HashMap(K, V)` (`put`, `get`, `has`, `remove`, `size`, `empty`, `clear`) |
| `<map.yvpl>` | Red-Black Tree `Map(K, V)` ($O(\log n)$ `insert`, `erase`, `find`, `contains`, `count`, `at`, `lower_bound`, `upper_bound`, `begin`/`next`/`keyOf`/`valOf`, `operator[]`/`operator[]=`, `size`, `empty`, `clear`) |
| `<hash_set.yvpl>` | `HashSet(T)` (`insert`, `has`, `remove`, `size`, `empty`, `clear`) |
| `<set.yvpl>` | Red-Black Tree `Set(T)` ($O(\log n)$ `insert`, `erase`, `find`, `contains`, `count`, `lower_bound`, `upper_bound`, `begin`/`next`/`valOf`, `size`, `empty`, `clear`) |
| `<std.yvpl>` | Umbrella header including all of the above |

---

## 12. Inline `<c> { ... }` & `<asm>` Interop

YVPL provides first-class inline C and assembly statements using `<c>` and `<asm>` tags so low-level I/O, math, OS calls, and hardware instructions live in library code without reserving `c` or `asm` as identifiers:

```c
// Inline C block (accesses YVPL variables directly)
double res = 0.0;
<c> { res = sqrt(x); }

// Inline assembly (C++-style string or GCC extended asm block)
<asm>("nop");
<asm> { "nop" }
```

Inline `<c> { ... }` and `<asm>` blocks are treated as impure by the compile-time evaluator, so `fixed` contracts still reject any binding that calls them.

---

## 13. Entry Point (`main`)

| Built-in | Signature / Behavior |
| :--- | :--- |
| `print(args...)` | Prints one or more values (`int`, `long`, `double`, `bool`, `char`, `string`) followed by a newline. |
| `readInput()` | Reads an `int` from `stdin` (returns `0` on EOF). |
| `assert(cond)` | Aborts execution with line info if `cond` is `false`. |

**Entry Point (`main`):**
A top-level `func main = () { ... };` (or `fn main = () { ... };`) serves as the program entry point. Returning an `int` sets the process exit code; omitting a return value exits with `0`.

---

## 12. Summary of Compile-Time Safety Checks

YVPLC rejects the following at compile time with `file:line:col` diagnostics:
1. **Atomic Scalar Patching:** Structurally patching `int`, `long`, `char`, `double`, or `bool`.
2. **Immutability Violation:** Assigning to, incrementing/decrementing, or passing a `const` variable or `in` parameter to `inout`.
3. **Law of Exclusivity Violation:** Aliasing a variable with an `inout` parameter at a call site (`swap(p, p)`).
4. **Implicit Slicing:** Passing or assigning a derived object (`Pos3D`) where an exact base object (`Pos`) is required without `as Pos`.
5. **Half-Slicing Prevention:** Reassigning a whole `Type+` parameter (`p = { ... }`).
6. **`fixed` Contract Violation:** Marking a binding `fixed` when it depends on runtime inputs, impure calls (`readInput`, `print`), dynamic array lengths, or dynamic shape/function mutations.

---

## 13. Grammar Summary (EBNF)

```ebnf
Program       := DeclStmt*

DeclStmt      := ("const" | "fixed")* ProtoSpec IDENT ("=" Expr)? ";"
ProtoSpec     := IDENT | "(" IDENT ("," IDENT)+ ")"

Stmt          := BlockStmt | DeclStmt | IfStmt | WhileStmt | ForStmt
               | ForInStmt | ReturnStmt | "break" ";" | "continue" ";"
               | "base" ";" | Expr ";"

BlockStmt     := "{" Stmt* "}"
IfStmt        := "if" "(" Expr ")" Stmt ("else" Stmt)?
WhileStmt     := "while" "(" Expr ")" Stmt
ForStmt       := "for" "(" (DeclStmtNoSemi | Expr)? ";" Expr? ";" Expr? ")" Stmt
ForInStmt     := "for" "(" IDENT "in" Expr ")" Stmt
ReturnStmt    := "return" Expr? ";"

PatchExpr     := IDENT? "{" (PatchItem ("," PatchItem)* ","?)? "}"
PatchItem     := "-" IDENT
               | ("const" | "fixed")* ProtoSpec IDENT ((":" | "=") Expr)?
               | IDENT (":" | "=") Expr

FuncExpr      := ("(" (Param ("," Param)*)? ")")? "{" FuncSlot* "}"
Param         := ("in" | "inout" | "take")? (IDENT "+"? IDENT | IDENT) ((":" | "=") Expr)?
FuncSlot      := ("before" | "after")? IDENT ":" (BlockStmt | Stmt)
               | Stmt

StmtValueExpr := "stmt" "{" Stmt* "}"
ArrayLitExpr  := "[" (Expr ("," Expr)* ","?)? "]"
```

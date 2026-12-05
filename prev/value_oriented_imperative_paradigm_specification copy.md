# Value-Oriented Imperative Paradigm (VOIP) — Proof of Concept Specification

## 1. Design Philosophy & Core Goals

This paradigm is a subparadigm of imperative programming built to unify **low-level C-like memory performance**, **object-oriented code reuse**, and **clean metaprogramming** under a single mental model.

Traditional systems languages like C++ split the world into separate mechanisms: structs for data, classes for inheritance, functions for behavior, and templates/macros for metaprogramming. This paradigm collapses all of them into one rule:

> **Core Axiom:** Everything is a value. Primitives, objects, types, functions, and statements are all plain values that are created, cloned, patched, and composed using the exact same syntax.

### Key Architectural Pillars

1. **Unified Primitive & Prototype Model:** Built-in types (`int`, `object`, `func`, etc.) are `const` root values. Declaring a new object, function, or alias uses the exact same clone-and-patch rule as deriving a subtype.
2. **No Classes or Vtables:** Object reuse is achieved through prototype cloning and overlay patching.
3. **Pure Value Semantics (No Reference Types):** There are no pointer or reference types (`&`, `&&`) cluttering the type system; zero-copy mutation and moves are handled via parameter passing modes.
4. **Homoiconic Imperative Functions:** Functions are structured values composed of addressable, labeled statement blocks that can be patched just like object fields.
5. **Implicit Hybrid Staging with Optional Safety Guards:** By default, the compiler automatically evaluates pure, bounded structural operations at compile time into flat C structs and direct native machine code, falling back seamlessly to a lightweight runtime when values depend on runtime state. An optional `fixed` keyword lets developers enforce zero-overhead compile-time resolution on performance-critical bindings.

## 2. Built-in Primitives, `const`, & Cloning Declarations

All built-in primitives are predefined `const` values. Because they are `const`, user code can clone them to derive new values or prototypes, but can never mutate the root primitives themselves.

### 2.1 Scalar vs. Structural Primitives (Atomic Scalar Rule)

To preserve register-level hardware performance, SIMD vectorization, and unambiguous arithmetic operators, built-in primitives are strictly divided into two categories:

*   **Scalar Primitives (`int`, `long`, `char`, `double`, `bool`):** Atomic, fixed-size values. They can be cloned with a new default value (e.g., `const int MaxHP = 100;`) or composed as fields inside an `object`, but they **cannot** be structurally patched with fields or slots.
*   **Structural Primitives (`object`, `func`, `stmt`):** Empty root containers (`{}`, `() {}`, and an empty statement) that support full field/slot cloning and patching.

```
// Valid: scalar cloned with a new default value
const int DefaultScore = 0;

// Valid: wrap a scalar in an object to attach metadata or behavior
object Health = {
    int val : 100,
    int max : 100
};

// Compile Error: scalar primitives are atomic and cannot be structurally patched
int TaggedInt = { int tag : 1 };
```

### 2.2 Clone-Declaration Syntax (`Prototype name;`)

Because `object` and `func` are ordinary `const` primitive values, every declaration follows one uniform rule:

*   `Prototype name;` — Clones `Prototype` as-is (preserving its exact layout, slots, and defaults).
*   `Prototype name = patch;` — Clones `Prototype` and applies the patch or value override.

This enables clean, zero-overhead prototype aliasing without special `typedef` or `using` keywords:

```
// Create immutable aliases for built-in structural primitives
const func fn;
const object obj;

// Use the aliases identically to 'func' and 'object'
obj Point = {
    int x : 0,
    int y : 0
};

fn greet = () {
    body: print("Hello");
};
```

### 2.3 `const` vs. `fixed`

`const` and `fixed` serve two distinct, complementary roles:

*   `const` enforces **immutability after initialization**. A `const` binding may still be initialized from a runtime value (e.g., `const int n = readInput();`).
*   `fixed` enforces **Tier 1 compile-time resolution**. It guarantees the compiler lowers the binding to flat static memory/machine code, failing the build if a runtime dependency would force a fallback.

## 3. Objects & Prototype Patching

Objects act simultaneously as flat memory structures (like C `struct`s), key-value maps, and prototype blueprints. There is no separate `class` definition versus `instance`—every object is a concrete value derived from the built-in `const` `object` primitive.

### 3.1 Base Object Declaration

```
object Pos = {
    int x : 5,
    int y : 6
};
```

### 3.2 Cloning & Overlay Patching (Inheritance)

Placing an existing object value in the type position creates a clone of its layout and default values, applies matching field overrides, and appends any new fields:

```
// Clones Pos, overrides 'y', and appends 'z'
Pos Pos3D = {
    int y : 10,
    int z : 0
};
```

### 3.3 Field Removal (`-`)

Fields can be explicitly dropped when deriving a narrower prototype:

```
// Clones Pos and removes 'y' (contains only int x : 5)
Pos Pos1D = {
    -y
};
```

### 3.4 Left-to-Right Composition

Multiple inheritance is replaced by deterministic left-to-right merging. If two prototypes share a field name, the later prototype (or the local body) wins—eliminating the diamond inheritance problem.

```
object Velocity = {
    int vx : 0,
    int vy : 0
};

(Pos, Velocity) Particle = {
    int mass : 1
};
```

## 4. Functions & Statements as Patchable Values

To give functions the same prototype-cloning capabilities as objects, a function is derived from the built-in `const` `func` primitive and contains two patchable components:

1. A **parameter map** (with optional default values).
2. An **ordered map of labeled statement slots**.

### 4.1 Base Function Declaration

```
func Attack = (int dmg : 10) {
    setup:  int total = dmg;
    scale:  total = total * 1;
    finish: return total;
};
```

### 4.2 Slot Overrides (Behavior Inheritance)

Cloning a function lets you add parameters and replace individual labeled slots without rewriting the rest of the body:

```
Attack CritAttack = (int mult : 2) {
    scale: total = total * mult;
};
```

### 4.3 Aspect Hooks (`before` and `after`)

Inject logic relative to existing slots for logging, validation, or instrumentation without altering the target slot itself:

```
Attack DebugAttack = {
    after  setup:  assert(total >= 0);
    before finish: print(total);
};
```

### 4.4 Extending Existing Slots (`base`)

Use the `base` keyword inside an overridden slot to execute the cloned prototype's original statements before or after adding new logic:

```
Attack ArmoredAttack = (int armor : 3) {
    scale: {
        base;
        total = total - armor;
    }
};
```

### 4.5 Parameter Specialization (Partial Evaluation)

Cloning a function while overriding only its default arguments lets the compiler constant-fold the specialized values directly into machine code:

```
Attack HeavyHit = (int dmg : 50) {};
```

### 4.6 Statements as First-Class Values (Metaprogramming)

Because statements themselves are values derived from `stmt`, a function slot is simply an ordered list of statement values. Ordinary imperative functions can inspect an object's fields and construct new functions programmatically—no macros, template syntax, or mandatory compile-time keywords required:

```
// A completely normal function—no special metaprogramming dialect needed.
func buildReset = (object Template) {
    func ResetFn = (inout Template target) {
        body: {}
    };

    for (field in Template.fields) {
        ResetFn.body.append(stmt { target.[field.name] = 0; });
    }
    return ResetFn;
};

// Implicitly resolved at compile time because Pos3D is statically known.
// The optional 'fixed' keyword guarantees the build fails if it ever falls back to runtime.
fixed func resetPos3D = buildReset(Pos3D);
```

## 5. Memory & Ownership: Mutable Value Semantics

Adding C++-style lvalue/rvalue references (`&`, `&&`) into the type system breaks metaprogramming simplicity (forcing type-stripping and forwarding rules), introduces pointer aliasing that prevents register optimizations, and reintroduces dangling-reference lifetime bugs.

Instead, **references do not exist as types**. Everything remains a plain value, and zero-copy efficiency is controlled strictly through **Parameter Passing Modes**.

| Mode | Programmer Mental Model | Compiler / Hardware Implementation |
| :--- | :--- | :--- |
| `in` *(default)* | Read-only access; value cannot be modified. | Passed in registers (small values) or as a hidden `const` pointer (large values). |
| `inout` | Mutates the caller's variable in place. | Passed as an exclusive `restrict` pointer. **Aliasing is forbidden.** |
| `take` | Consumes the caller's value (ownership transfer). | Direct move / register handoff; replaces C++ rvalue references (`&&`). |

### The Law of Exclusivity

An `inout` parameter guarantees exclusive access for the duration of the call. Passing the same variable twice as mutable arguments (e.g., `swap(p, p)`) is rejected at compile time. Because the compiler knows `a` and `b` cannot alias in memory, it can aggressively keep fields in CPU registers.

```
func swap = (inout Pos a, inout Pos b) {
    Pos temp = take a;
    a = take b;
    b = take temp;
};
```

## 6. Polymorphism & Slicing Prevention

Implicit object slicing (silently dropping extra fields when passing `Pos3D` into a function expecting `Pos`) causes silent data loss and **half-slicing bugs** when combined with `inout` mutation (resetting `x` and `y` while leaving `z` stale).

This paradigm forbids implicit slicing and solves polymorphism with two explicit tools:

### 6.1 Explicit Projection (`as`)

When a caller genuinely wants a narrowed copy of a derived object, they must state the projection explicitly:

```
Pos3D point = { x: 3, y: 4, z: 9 };
draw2D(point as Pos); // Explicit: copies only { x: 3, y: 4 }
```

### 6.2 Structural Matching (`Type+`) & Prefix Inheritance

A parameter marked with `+` accepts the base prototype or any object derived from it that preserves its required fields:

```
// Exact match: only accepts Pos (or explicit 'as Pos'). Whole reassignment allowed.
func resetExact = (inout Pos p) {
    p = { x: 0, y: 0 };
};

// Structural match: accepts Pos, Pos3D, Particle, etc., without copying or slicing 'z'.
func shiftX = (inout Pos+ p, int dx) {
    p.x = p.x + dx;
};
```

**Optimization via Prefix Inheritance:** When extending `Pos` into `Pos3D`, the compiler guarantees `x` and `y` remain at byte offsets `0` and `4` (just like C struct embedding). As long as `Pos+` disallows whole-object reassignment (preventing half-slicing), `shiftX` compiles to a **single** machine-code function that operates directly on the shared memory prefix—avoiding both template code bloat and data copies.

## 7. Hybrid Execution Model: Compiler + Tiny Runtime

Because the syntax for mutating data and the syntax for patching structure are identical, runtime branching can create values whose shape is not known until execution:

```
int choice = readInput();

Pos p;                      // 8 bytes (cloned with default x: 5, y: 6)
if (choice == 1) {
    p = Pos { int z : 10 }; // Dynamically extends to 12 bytes
}
```

Rather than forcing separate compile-time/runtime dialects or paying the cost of a heavy VM/JIT, the language uses **implicit binding-time analysis** backed by a **two-tier hybrid architecture**.

### 7.1 Two-Tier Optimization Matrix

| Scenario | Handled By | Memory Representation | Runtime Cost |
| :--- | :--- | :--- | :--- |
| **Static shape & code (Tier 1)** | Compiler | Flat C struct (`{ x, y }`), no header; inlined native code. | **Zero** (pure C speed) |
| **Bounded dynamic branches (Tier 2)** | Compiler | Stack-allocated tagged union (`max` branch size + 2-byte Shape ID). | 1 tag check on dynamic fields |
| **Unbounded dynamic growth (Tier 3)** | Tiny Runtime | Shape pointer + Small-Buffer Layout (inline storage, spills to heap if exceeded). | 1 pointer indirection + cached offset |
| **Runtime-patched function (Tier 3)** | Tiny Runtime | Flat **Slot-Pointer Table** pointing to pre-compiled native slot blocks. | 1 indirect call per patched slot |

### 7.2 Implicit Staging Rules & The `fixed` Safety Keyword

By default, the programmer writes plain imperative code without phase annotations. The compiler automatically promotes any expression to **Tier 1 (compile-time)** when all four conditions hold:

1. **Static Inputs:** All values controlling structural edits or control flow are known at compile time (including across module boundaries via shared compiler IR).
2. **Purity:** The computation triggers no observable runtime side effects (such as I/O, system clock reads, or external FFI calls).
3. **Bounded Execution:** Evaluation finishes within the compiler's configurable step and memory budget, preventing accidental infinite loops from hanging builds.
4. **Deterministic Layout:** Every resulting object shape and function slot graph resolves to a single static target.

If any condition is not met, the compiler smoothly lowers the value to **Tier 2** (bounded stack union) or **Tier 3** (tiny runtime).

#### Preventing Silent Fallbacks with `fixed`

Purely automatic staging carries two risks: a small edit (such as referencing a runtime flag inside a builder function) can silently degrade a hot-path struct into a dynamic heap object, or defer a missing-field typo from a compile-time error to a runtime panic.

To eliminate these risks while keeping automatic detection as the default, the language provides the optional `fixed` safety modifier:

*   `fixed` **never changes program semantics**—it only enforces a compiler contract.
*   Any binding marked `fixed` **must** lower to Tier 1 static layout and machine code. If runtime state, side effects, or budget limits would force a Tier 2/3 fallback, compilation fails immediately with a diagnostic explaining which runtime dependency broke static resolution.

```
// Default behavior: resolves statically if possible, falls back to runtime if needed.
Pos dynamicPos = makePos(readInput());

// Safety-checked behavior: guaranteed zero-overhead Tier 1 layout.
// Fails to compile if 'makePos' cannot be fully folded at compile time.
fixed Pos staticPos = makePos(3);
```

### 7.3 Interned Shape Transition Graph (No Descriptor Refcounting)

Reference-counting type descriptors on every object copy destroys cache locality and adds memory-write overhead to hot loops. Instead, the tiny runtime manages dynamic object layouts using an **Interned Shape Transition Graph** allocated inside a lightweight bump arena:

*   Each **Shape** node stores its parent Shape pointer, the added/removed field metadata, total byte size, and a small child-transition list.
*   Extending `Pos` with `int z` walks the transition edge `Shape_Pos -> ("int z") -> Shape_Pos3D`.
*   Any other branch performing the same extension traverses the exact same edge and receives the **exact same Shape pointer** (automatic deduplication).
*   Because the set of structural transitions in a program is bounded, shapes persist in the arena with **zero reference-counting overhead** during object creation, copying, or destruction.

### 7.4 Prefix Layout & Tombstones for Runtime Removal

*   **Appending fields:** New fields always append at the end of the memory buffer. Existing fields keep fixed byte offsets, so reading `p.x` remains a single $O(1)$ offset load—never a hash-map lookup.
*   **Removing fields (`-y`) at runtime:** Shifting subsequent fields backward would break prefix offsets. Instead, the child Shape marks `y` with a **tombstone** (inaccessible to user code) while leaving its bytes untouched in memory, keeping every remaining field offset intact.

### 7.5 JIT-Free Runtime Function Patching

Every labeled slot in a function is compiled ahead-of-time into standard native machine code operating on a shared function frame struct.

*   If a function is statically finalized (Tier 1), the compiler inlines all slots into one contiguous native function.
*   If a function is patched inside a runtime branch (Tier 3), the runtime represents the function value as a compact **Slot-Pointer Table**:

```
// Internal runtime representation of a dynamically patched Attack value
struct RuntimeAttack {
    void (*setup)(AttackFrame*);
    void (*scale)(AttackFrame*);
    void (*finish)(AttackFrame*);
};
```

Cloning and overriding `scale:` at runtime simply copies three function pointers and swaps the `scale` pointer to the pre-compiled replacement slot—delivering dynamic behavioral inheritance with zero JIT overhead.

## 8. Complete Proof-of-Concept Example

```
// 0. Optional immutable aliases for built-in const structural primitives
const func fn;
const object obj;

// 1. Base object prototypes
const obj Pos = {
    int x : 0,
    int y : 0
};

const obj Stats = {
    int hp : 100,
    int armor : 5
};

// 2. Composition & prototype patching (implicitly Tier 1; 'fixed' enforces it)
fixed const (Pos, Stats) Entity = {
    int z : 0
};

// 3. Base patchable function using the 'fn' alias
const fn CalculateDamage = (int raw : 20, in Stats+ target) {
    setup:    int finalDmg = raw;
    mitigate: finalDmg = finalDmg - target.armor;
    clamp:    if (finalDmg < 0) { finalDmg = 0; }
    finish:   return finalDmg;
};

// 4. Function patching with slot override, 'base', and hooks
fixed const CalculateDamage PiercingDebugDamage = (double pierce : 0.5) {
    mitigate: {
        base;
        finalDmg = finalDmg + (int)(target.armor * pierce);
    }
    before finish: print(finalDmg);
};

// 5. Structural matching ('Pos+') + exclusive mutation ('inout')
const fn translateX = (inout Pos+ obj, int delta) {
    obj.x = obj.x + delta;
};

fn main = () {
    Entity player = { x: 10, hp: 120 };
    translateX(player, 5); // Zero copy, preserves y, z, hp, armor

    // Explicit projection prevents accidental slicing
    Pos mapMarker = player as Pos;

    // Implicit runtime fallback: compiler uses a stack tagged union + slot table
    CalculateDamage activeFormula;
    if (readInput() == 1) {
        activeFormula = PiercingDebugDamage;
    }

    int dmg = activeFormula(40, player);
    player.hp = player.hp - dmg;
    return player.hp;
};
```

## 9. Syntax Quick Reference

| Feature | Syntax | Description |
| :--- | :--- | :--- |
| Scalar Primitives | `int`, `long`, `char`, `double`, `bool` | Built-in `const` atomic values; register-sized, cannot be structurally patched. |
| Structural Primitives | `object`, `func`, `stmt` | Built-in `const` empty root prototypes that support field/slot patching. |
| Plain Clone / Alias | `Prototype name;` | Clones `Prototype` as-is (e.g., `const func fn;`, `Pos p;`). |
| Base Object | `object Name = { type k : v };` | Clones `object` and patches fields to define a prototype value. |
| Clone & Patch | `Base Derived = { type k : v };` | Clones `Base`, overrides matching keys, appends new keys. |
| Remove Field | `Base Narrow = { -field };` | Drops `field` (compile-time shrink or runtime tombstone). |
| Composition | `(A, B) Combined = { ... };` | Left-to-right prototype merge; right overrides left. |
| Base Function | `func F = (params) { slot: ... };` | Clones `func` with addressable statement slots. |
| Patch Function | `F Derived = (extra) { slot: ... };` | Clones `F`, overrides named slots or default parameters. |
| Slot Hooks | `before slot: ...` / `after slot: ...` | Injects statements immediately before or after a slot. |
| Base Logic | `base;` | Invokes the prototype's original statements inside an overridden slot. |
| Passing Modes | `in` / `inout` / `take` | Read-only borrow, exclusive in-place mutation, or ownership move. |
| Structural Match | `Type+` | Accepts `Type` or any derived prototype via prefix layout. |
| Explicit Slice | `val as BaseType` | Explicitly projects a derived value down to a narrower prototype. |
| Immutability | `const Type name = expr;` | Prevents mutation after initialization (works for compile-time or runtime values). |
| Static Guard | `fixed Type name = expr;` | Optional contract guaranteeing Tier 1 compile-time resolution (fails build on runtime fallback). |
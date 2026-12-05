# Value-Oriented Imperative Paradigm (VOIP) — Proof of Concept Specification

## 1. Design Philosophy & Core Goals

This paradigm is a subparadigm of imperative programming built to unify **low-level C-like memory performance**, **object-oriented code reuse**, and **clean metaprogramming** under a single mental model.

Traditional systems languages like C++ split the world into separate mechanisms: structs for data, classes for inheritance, functions for behavior, and templates/macros for metaprogramming. This paradigm collapses all of them into one rule:

> **Core Axiom:** Everything is a value. Primitives, objects, types, functions, and statements are all plain values that are created, cloned, patched, and composed using the exact same syntax.

### Key Architectural Pillars

1. **No Classes or Vtables:** Object reuse is achieved through prototype cloning and overlay patching.
2. **Pure Value Semantics (No Reference Types):** There are no pointer or reference types (`&`, `&&`) cluttering the type system; zero-copy mutation and moves are handled via parameter passing modes.
3. **Homoiconic Imperative Functions:** Functions are structured values composed of addressable, labeled statement blocks that can be patched just like object fields.
4. **Implicit Hybrid Staging with Optional Safety Guards:** By default, the compiler automatically evaluates pure, bounded structural operations at compile time into flat C structs and direct native machine code, falling back seamlessly to a lightweight runtime when values depend on runtime state. An optional `fixed` keyword lets developers enforce zero-overhead compile-time resolution on performance-critical bindings.

## 2. Objects & Prototype Patching

Objects act simultaneously as flat memory structures (like C `struct`s), key-value maps, and prototype blueprints. There is no separate `class` definition versus `instance`—every object is a concrete value that can serve as the prototype for a new value.

### 2.1 Base Object Declaration

Primitive types include `int`, `long`, `char`, `double`, and `bool`. Objects group typed fields with default values:

```c
object Pos = {
    int x : 5,
    int y : 6
};
```

### 2.2 Cloning & Overlay Patching (Inheritance)

Placing an existing object value in the type position creates a clone of its layout and default values, applies matching field overrides, and appends any new fields:

```c
// Clones Pos, overrides 'y', and appends 'z'
Pos Pos3D = {
    int y : 10,
    int z : 0
};
```

### 2.3 Field Removal (`-`)

Fields can be explicitly dropped when deriving a narrower prototype:

```c
// Clones Pos and removes 'y' (contains only int x : 5)
Pos Pos1D = {
    -y
};
```

### 2.4 Left-to-Right Composition

Multiple inheritance is replaced by deterministic left-to-right merging. If two prototypes share a field name, the later prototype (or the local body) wins—eliminating the diamond inheritance problem.

```c
object Velocity = {
    int vx : 0,
    int vy : 0
};

(Pos, Velocity) Particle = {
    int mass : 1
};
```

## 3. Functions & Statements as Patchable Values

To give functions the same prototype-cloning capabilities as objects, a function is defined as a structured value containing two patchable components:

1. A **parameter map** (with optional default values).
2. An **ordered map of labeled statement slots**.

### 3.1 Base Function Declaration

```c
func Attack = (int dmg : 10) {
    setup:  int total = dmg;
    scale:  total = total * 1;
    finish: return total;
};
```

### 3.2 Slot Overrides (Behavior Inheritance)

Cloning a function lets you add parameters and replace individual labeled slots without rewriting the rest of the body:

```c
Attack CritAttack = (int mult : 2) {
    scale: total = total * mult;
};
```

### 3.3 Aspect Hooks (`before` and `after`)

Inject logic relative to existing slots for logging, validation, or instrumentation without altering the target slot itself:

```c
Attack DebugAttack = {
    after  setup:  assert(total >= 0);
    before finish: print(total);
};
```

### 3.4 Extending Existing Slots (`base`)

Use the `base` keyword inside an overridden slot to execute the cloned prototype's original statements before or after adding new logic:

```c
Attack ArmoredAttack = (int armor : 3) {
    scale: {
        base;
        total = total - armor;
    }
};
```

### 3.5 Parameter Specialization (Partial Evaluation)

Cloning a function while overriding only its default arguments lets the compiler constant-fold the specialized values directly into machine code:

```c
Attack HeavyHit = (int dmg : 50) {};
```

### 3.6 Statements as First-Class Values (Metaprogramming)

Because statements themselves are values, a function slot is simply an ordered list of statement values. Ordinary imperative functions can inspect an object's fields and construct new functions programmatically—no macros, template syntax, or mandatory compile-time keywords required:

```c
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

## 4. Memory & Ownership: Mutable Value Semantics

Adding C++-style lvalue/rvalue references (`&`, `&&`) into the type system breaks metaprogramming simplicity (forcing type-stripping and forwarding rules), introduces pointer aliasing that prevents register optimizations, and reintroduces dangling-reference lifetime bugs.

Instead, **references do not exist as types**. Everything remains a plain value, and zero-copy efficiency is controlled strictly through **Parameter Passing Modes**.

| Mode | Programmer Mental Model | Compiler / Hardware Implementation |
| :--- | :--- | :--- |
| `in` *(default)* | Read-only access; value cannot be modified. | Passed in registers (small values) or as a hidden `const` pointer (large values). |
| `inout` | Mutates the caller's variable in place. | Passed as an exclusive `restrict` pointer. **Aliasing is forbidden.** |
| `take` | Consumes the caller's value (ownership transfer). | Direct move / register handoff; replaces C++ rvalue references (`&&`). |

### The Law of Exclusivity

An `inout` parameter guarantees exclusive access for the duration of the call. Passing the same variable twice as mutable arguments (e.g., `swap(p, p)`) is rejected at compile time. Because the compiler knows `a` and `b` cannot alias in memory, it can aggressively keep fields in CPU registers.

```c
func swap = (inout Pos a, inout Pos b) {
    Pos temp = take a;
    a = take b;
    b = take temp;
};
```

## 5. Polymorphism & Slicing Prevention

Implicit object slicing (silently dropping extra fields when passing `Pos3D` into a function expecting `Pos`) causes silent data loss and **half-slicing bugs** when combined with `inout` mutation (resetting `x` and `y` while leaving `z` stale).

This paradigm forbids implicit slicing and solves polymorphism with two explicit tools:

### 5.1 Explicit Projection (`as`)

When a caller genuinely wants a narrowed copy of a derived object, they must state the projection explicitly:

```c
Pos3D point = { x: 3, y: 4, z: 9 };
draw2D(point as Pos); // Explicit: copies only { x: 3, y: 4 }
```

### 5.2 Structural Matching (`Type+`) & Prefix Inheritance

A parameter marked with `+` accepts the base prototype or any object derived from it that preserves its required fields:

```c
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

## 6. Hybrid Execution Model: Compiler + Tiny Runtime

Because the syntax for mutating data and the syntax for patching structure are identical, runtime branching can create values whose shape is not known until execution:

```c
int choice = readInput();

Pos p = {};                 // 8 bytes
if (choice == 1) {
    p = Pos { int z : 10 }; // Dynamically extends to 12 bytes
}
```

Rather than forcing separate compile-time/runtime dialects or paying the cost of a heavy VM/JIT, the language uses **implicit binding-time analysis** backed by a **two-tier hybrid architecture**.

### 6.1 Two-Tier Optimization Matrix

| Scenario | Handled By | Memory Representation | Runtime Cost |
| :--- | :--- | :--- | :--- |
| **Static shape & code (Tier 1)** | Compiler | Flat C struct (`{ x, y }`), no header; inlined native code. | **Zero** (pure C speed) |
| **Bounded dynamic branches (Tier 2)** | Compiler | Stack-allocated tagged union (`max` branch size + 2-byte Shape ID). | 1 tag check on dynamic fields |
| **Unbounded dynamic growth (Tier 3)** | Tiny Runtime | Shape pointer + Small-Buffer Layout (inline storage, spills to heap if exceeded). | 1 pointer indirection + cached offset |
| **Runtime-patched function (Tier 3)** | Tiny Runtime | Flat **Slot-Pointer Table** pointing to pre-compiled native slot blocks. | 1 indirect call per patched slot |

### 6.2 Implicit Staging Rules & The `fixed` Safety Keyword

By default, the programmer writes plain imperative code without phase annotations. The compiler automatically promotes any expression to **Tier 1 (compile-time)** when all four conditions hold:

1. **Static Inputs:** All values controlling structural edits or control flow are known at compile time (including across module boundaries via shared compiler IR).
2. **Purity:** The computation triggers no observable runtime side effects (such as I/O, system clock reads, or external FFI calls).
3. **Bounded Execution:** Evaluation finishes within the compiler's configurable step and memory budget, preventing accidental infinite loops from hanging builds.
4. **Deterministic Layout:** Every resulting object shape and function slot graph resolves to a single static target.

If any condition is not met, the compiler smoothly lowers the value to **Tier 2** (bounded stack union) or **Tier 3** (tiny runtime).

#### Preventing Silent Fallbacks with `fixed`

Purely automatic staging carries two risks: a small edit (such as referencing a runtime flag inside a builder function) can silently degrade a hot-path struct into a dynamic heap object, or defer a missing-field typo from a compile-time error to a runtime panic.

To eliminate these risks while keeping automatic detection as the default, the language provides the optional `fixed` safety modifier:

* `fixed` **never changes program semantics**—it only enforces a compiler contract.
* Any binding marked `fixed` **must** lower to Tier 1 static layout and machine code. If runtime state, side effects, or budget limits would force a Tier 2/3 fallback, compilation fails immediately with a diagnostic explaining which runtime dependency broke static resolution.

```c
// Default behavior: resolves statically if possible, falls back to runtime if needed.
Pos dynamicPos = makePos(readInput());

// Safety-checked behavior: guaranteed zero-overhead Tier 1 layout.
// Fails to compile if 'makePos' cannot be fully folded at compile time.
fixed Pos staticPos = makePos(3);
```

### 6.3 Interned Shape Transition Graph (No Descriptor Refcounting)

Reference-counting type descriptors on every object copy destroys cache locality and adds memory-write overhead to hot loops. Instead, the tiny runtime manages dynamic object layouts using an **Interned Shape Transition Graph** allocated inside a lightweight bump arena:

* Each **Shape** node stores its parent Shape pointer, the added/removed field metadata, total byte size, and a small child-transition list.
* Extending `Pos` with `int z` walks the transition edge `Shape_Pos -> ("int z") -> Shape_Pos3D`.
* Any other branch performing the same extension traverses the exact same edge and receives the **exact same Shape pointer** (automatic deduplication).
* Because the set of structural transitions in a program is bounded, shapes persist in the arena with **zero reference-counting overhead** during object creation, copying, or destruction.

### 6.4 Prefix Layout & Tombstones for Runtime Removal

* **Appending fields:** New fields always append at the end of the memory buffer. Existing fields keep fixed byte offsets, so reading `p.x` remains a single $O(1)$ offset load—never a hash-map lookup.
* **Removing fields (`-y`) at runtime:** Shifting subsequent fields backward would break prefix offsets. Instead, the child Shape marks `y` with a **tombstone** (inaccessible to user code) while leaving its bytes untouched in memory, keeping every remaining field offset intact.

### 6.5 JIT-Free Runtime Function Patching

Every labeled slot in a function is compiled ahead-of-time into standard native machine code operating on a shared function frame struct.

* If a function is statically finalized (Tier 1), the compiler inlines all slots into one contiguous native function.
* If a function is patched inside a runtime branch (Tier 3), the runtime represents the function value as a compact **Slot-Pointer Table**:

```c
// Internal runtime representation of a dynamically patched Attack value
struct RuntimeAttack {
    void (*setup)(AttackFrame*);
    void (*scale)(AttackFrame*);
    void (*finish)(AttackFrame*);
};
```

Cloning and overriding `scale:` at runtime simply copies three function pointers and swaps the `scale` pointer to the pre-compiled replacement slot—delivering dynamic behavioral inheritance with zero JIT overhead.

## 7. Complete Proof-of-Concept Example

```c
// 1. Base object prototypes
object Pos = {
    int x : 0,
    int y : 0
};

object Stats = {
    int hp : 100,
    int armor : 5
};

// 2. Composition & prototype patching (implicitly Tier 1; 'fixed' enforces it)
fixed (Pos, Stats) Entity = {
    int z : 0
};

// 3. Base patchable function
func CalculateDamage = (int raw : 20, in Stats+ target) {
    setup:    int finalDmg = raw;
    mitigate: finalDmg = finalDmg - target.armor;
    clamp:    if (finalDmg < 0) { finalDmg = 0; }
    finish:   return finalDmg;
};

// 4. Function patching with slot override, 'base', and hooks
fixed CalculateDamage PiercingDebugDamage = (double pierce : 0.5) {
    mitigate: {
        base;
        finalDmg = finalDmg + (int)(target.armor * pierce);
    }
    before finish: print(finalDmg);
};

// 5. Structural matching ('Pos+') + exclusive mutation ('inout')
func translateX = (inout Pos+ obj, int delta) {
    obj.x = obj.x + delta;
};

func main = () {
    Entity player = { x: 10, hp: 120 };
    translateX(player, 5); // Zero copy, preserves y, z, hp, armor

    // Explicit projection prevents accidental slicing
    Pos mapMarker = player as Pos;

    // Implicit runtime fallback: compiler uses a stack tagged union + slot table
    CalculateDamage activeFormula = CalculateDamage;
    if (readInput() == 1) {
        activeFormula = PiercingDebugDamage;
    }

    int dmg = activeFormula(40, player);
    player.hp = player.hp - dmg;
    return player.hp;
};
```

## 8. Syntax Quick Reference

| Feature | Syntax | Description |
| :--- | :--- | :--- |
| Base Object | `object Name = { type k : v };` | Defines a concrete prototype value. |
| Clone & Patch | `Base Derived = { type k : v };` | Clones `Base`, overrides matching keys, appends new keys. |
| Remove Field | `Base Narrow = { -field };` | Drops `field` (compile-time shrink or runtime tombstone). |
| Composition | `(A, B) Combined = { ... };` | Left-to-right prototype merge; right overrides left. |
| Base Function | `func F = (params) { slot: ... };` | Defines a function value with addressable statement slots. |
| Patch Function | `F Derived = (extra) { slot: ... };` | Clones `F`, overrides named slots or default parameters. |
| Slot Hooks | `before slot: ...` / `after slot: ...` | Injects statements immediately before or after a slot. |
| Base Logic | `base;` | Invokes the prototype's original statements inside an overridden slot. |
| Passing Modes | `in` / `inout` / `take` | Read-only borrow, exclusive in-place mutation, or ownership move. |
| Structural Match | `Type+` | Accepts `Type` or any derived prototype via prefix layout. |
| Explicit Slice | `val as BaseType` | Explicitly projects a derived value down to a narrower prototype. |
| Static Guard | `fixed Type name = expr;` | Optional contract guaranteeing Tier 1 compile-time resolution (fails build on runtime fallback). |
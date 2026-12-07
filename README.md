# YVPL & YVPLC

**YVPL** is a proof-of-concept programming language implementing the **Value-Driven Paradigm**, where primitives, objects, arrays, functions, and statements are all plain values created, cloned, patched, and composed with one uniform syntax.

**YVPLC** is the C++20 compiler for YVPL (built with `g++-16` and [Ali's Build System](alis-build-system/README.md)), targeting clean C11 code compiled with `gcc-16` and linked against a tiny C runtime.

- **Language Reference:** [Docs/yvpl_language_reference.md](Docs/yvpl_language_reference.md) — complete YVPL syntax, operators, types, built-ins, and grammar.
- **Paradigm Specification:** [Docs/value_driven_paradigm_specification.md](Docs/value_driven_paradigm_specification.md) — design philosophy and architectural specification of the Value-Driven Paradigm.

---

## Key Features

- **Unified Prototype Model:** Built-in scalar (`int`, `long`, `char`, `double`, `bool`) and structural (`object`, `array`, `func`, `stmt`) types are `const` root values. Declaring a variable, alias, or subtype uses the same clone-and-patch syntax (`Prototype name;` / `Prototype name = patch;`).
- **Atomic Scalar Rule:** Scalar primitives cannot be structurally patched, preserving register-level hardware performance.
- **Prototype Objects & Composition:** Overlay patching (`Pos Pos3D = { int y : 10, int z : 0 };`), field removal (`-y`), and deterministic left-to-right composition (`(Pos, Stats) Entity = { ... };`).
- **Zero-Byte Static Methods vs. Dynamic Dispatch:** `const func` fields inside objects occupy zero bytes per instance; mutable `func` fields store per-instance swappable function pointers.
- **Minimal `array` & Generic Containers:** Compile-time lengths lower to flat stack arrays (Tier 1); runtime lengths lower to owned heap blocks (`YvplArray`, Tier 3) with automatic scope cleanup and $O(1)$ `take` moves. Plain functions returning `object` values (e.g. `Vector(int)`) provide generics without template syntax.
- **Homoiconic Patchable Functions & `stmt` Metaprogramming:** Functions consist of addressable labeled slots supporting overrides, `before`/`after` hooks, `base;` extension, parameter specialization, and first-class `stmt { ... }` construction with `for (field in Template.fields)` and `target.[field.name]` splicing.
- **Mutable Value Semantics & Safety:** No reference types (`&`/`&&`). Parameter passing modes (`in`, `inout`, `take`) enforce the **Law of Exclusivity** at compile time. Implicit slicing is forbidden; polymorphism uses explicit `as` projection and zero-copy `Type+` structural prefix matching.
- **Implicit Hybrid Staging + `fixed`:** Pure, bounded operations automatically lower to Tier 1 native C structs/arrays/code, falling back seamlessly to Tier 2/3 runtime dispatch (tagged function thunks, `YvplArray`, and an Interned Shape Transition Graph with 64-byte Small-Buffer Optimization and tombstones). Adding `fixed` guarantees Tier 1 resolution or fails the build.

---

## Requirements

- `g++-16` (C++20) and `gcc-16` (C11) on `PATH`
- Ali's Build System (`./abs`, included in the repository root)

---

## Building & Testing

```bash
# Build YVPLC (runs main.abs)
./abs

# Run the full YVPL test suite (positive + negative compile-error tests)
./abs test.abs

# Clean build artifacts and ABS cache
./abs clean.abs
```

---

## Using YVPLC

```bash
./build/yvplc <input.yvpl> [options]
```

| Option | Description |
| :--- | :--- |
| `-o <file>` | Output executable path (default: `a.out`) |
| `--emit-c <file>` | Save generated C11 source to `<file>` |
| `--c-only` | Emit C source only without invoking `gcc-16` |
| `--cc <compiler>` | Override C compiler (default: `gcc-16`) |
| `--runtime <dir>` | Path to the YVPL runtime directory |
| `-I <dir>` | Add an `#include` search directory |
| `--std <dir>` | Path to the YVPL standard library directory (default: `stdlib/`) |
| `--run` | Execute the compiled binary immediately |

### Example

```bash
./build/yvplc tests/01_poc_complete.yvpl -o build/poc --emit-c build/poc.c
echo 1 | ./build/poc
```

---

## Quick Language Example

```c
const func fn;
const object obj;

const obj Pos = {
    int x : 0,
    int y : 0,

    const fn translateX = (inout self, int delta) {
        self.x = self.x + delta;
    }
};

const obj Stats = {
    int hp : 100,
    int armor : 5
};

fixed const (Pos, Stats) Entity = {
    int z : 0
};

const fn CalculateDamage = (int raw : 20, in Stats+ target) {
    setup:    int finalDmg = raw;
    mitigate: finalDmg = finalDmg - target.armor;
    clamp:    if (finalDmg < 0) { finalDmg = 0; }
    finish:   return finalDmg;
};

fixed const CalculateDamage PiercingDebugDamage = (double pierce : 0.5) {
    mitigate:
        base;
        finalDmg = finalDmg + (int)(target.armor * pierce);
    before finish: print(finalDmg);
};

fn main = () {
    Entity player = { x: 10, hp: 120 };
    player.translateX(5);

    CalculateDamage activeFormula;
    if (readInput() == 1) {
        activeFormula = PiercingDebugDamage;
    }

    int dmg = activeFormula(40, player);
    player.hp = player.hp - dmg;
    return player.hp;
};
```

---

## Project Layout

```text
.
├── abs                                    # Ali's Build System executable
├── main.abs                               # Default ABS build script (builds build/yvplc)
├── test.abs                               # Runs positive & negative YVPL tests
├── clean.abs                              # Cleans build/ and .abs/
├── Docs/                                  # Documentation
│   ├── yvpl_language_reference.md         # Complete YVPL language syntax & reference
│   └── value_driven_paradigm_specification.md # Value-Driven Paradigm specification
├── include/                               # Compiler C++20 headers
│   ├── ast.hpp                            # AST definitions (exprs, stmts, patches, slots, hooks)
│   ├── codegen.hpp                        # C11 code generator interface
│   ├── diagnostics.hpp                    # Source locations & error/warning engine
│   ├── lexer.hpp                          # Lexer interface
│   ├── model.hpp                          # Prototype, Shape, Array, Func, ConstVal & Tier models
│   ├── parser.hpp                         # Recursive-descent parser interface
│   ├── preprocessor.hpp                   # #include preprocessor with include-once guards
│   ├── sema.hpp                           # Semantic analyzer & compile-time staging evaluator
│   └── token.hpp                          # Token kinds & Token struct
├── src/                                   # Compiler C++20 sources
│   ├── main.cpp                           # CLI driver (yvplc)
│   ├── preprocessor.cpp                   # #include resolver
│   ├── lexer.cpp                          # Tokenizer
│   ├── parser.cpp                         # Parser
│   ├── sema.cpp                           # Type checking, exclusivity, fixed & metaprogramming evaluator
│   └── codegen.cpp                        # C11 backend (Tier 1/2/3 lowering)
├── stdlib/                                # YVPL Standard Library (#include <...>)
│   ├── std.yvpl                           # Umbrella header including all stdlib modules
│   ├── io.yvpl                            # Overloaded write, print(any), generic read(T), assert (via c {})
│   ├── math.yvpl                          # abs, min, max, clamp, sqrt, pow, floor, ceil, sin, cos, log, gcd, lcm
│   ├── string.yvpl                        # Dynamic String (backed by owned array of char)
│   ├── pair.yvpl                          # Generic Pair(A, B) & Optional(T)
│   ├── vector.yvpl                        # Generic Vector(T)
│   ├── stack.yvpl                         # Generic Stack(T)
│   ├── queue.yvpl                         # Generic Queue(T)
│   ├── deque.yvpl                         # Generic Deque(T)
│   ├── linked_list.yvpl                   # Generic arena-backed LinkedList(T)
│   ├── priority_queue.yvpl                # Generic PriorityQueue(T) (max-heap) & MinPriorityQueue(T)
│   ├── hash_map.yvpl                      # Generic open-addressing HashMap(K, V)
│   ├── map.yvpl                           # Generic arena-backed Red-Black Tree Map(K, V)
│   ├── hash_set.yvpl                      # Generic open-addressing HashSet(T)
│   └── set.yvpl                           # Generic arena-backed Red-Black Tree Set(T)
├── runtime/                               # Tiny C runtime for Tier 2/3
│   ├── yvpl_runtime.h                     # Runtime header (YvplArray, YvplShape, YvplDynObj, I/O)
│   └── yvpl_runtime.c                     # Owned heap arrays, Interned Shape Transition Graph & SBO
├── tests/                                 # YVPL test suite
│   ├── 01_poc_complete.yvpl               # Section 9 complete proof-of-concept example
│   ├── 02_objects_and_methods.yvpl        # Cloning, patching, removal, composition, methods, unary ops
│   ├── 03_functions_and_hooks.yvpl        # Slot overrides, before/after hooks, base;, specialization
│   ├── 04_arrays_and_vector.yvpl          # Tier 1/3 arrays & generic Vector(int) container
│   ├── 05_ownership_and_poly.yvpl         # in/inout/take, swap, Type+ prefix inheritance, as projection
│   ├── 06_metaprogramming.yvpl            # stmt values, Template.fields, buildReset(Pos3D)
│   ├── 07_dynamic_tier2_tier3.yvpl        # Runtime shape extension/tombstones & function patching
│   ├── 08_stdlib_containers.yvpl          # All stdlib generic containers via #include <std.yvpl>
│   ├── 09_stdlib_math_and_string.yvpl     # Stdlib math functions & dynamic String
│   ├── 10_operator_overloading.yvpl       # C++-style operator overloading (String, Vector, Map, Vec2)
│   ├── 11_inline_c_and_asm.yvpl           # Inline <c> { ... } and <asm>("...") / <asm> { ... } blocks
│   ├── 12_generic_io_and_overloads.yvpl   # Generic read(T), overloaded write/math, print(String & object)
│   ├── 13_rbtree_map_set.yvpl             # Arena-backed Red-Black Tree Map(K, V) & Set(T) stress test
│   ├── 14_none_and_optional_recursive.yvpl # `none` unit type, stack `int?`, recursive `Node?` & `TreeNode?`
│   ├── 15_ambiguity_fixes.yvpl            # Ternary vs `Type?`, `<c>`/`<asm>`, runtime clone, conditional `take`, slot scopes
│   ├── 16_compound_assign_and_for_in.yvpl # Compound assignments (+=..>>=), `vec[i] +=`, runtime `for-in` & `inout`
│   ├── 17_public_private.yvpl             # C++-style `public:` / `protected:` / `private:` encapsulation & stdlib invariants
│   └── errors/                            # Negative compile-time safety tests
│       ├── err_atomic_scalar.yvpl         # Rejects structural patching of scalar primitives
│       ├── err_const_mut.yvpl             # Rejects mutating const values
│       ├── err_exclusivity.yvpl           # Rejects inout aliasing (swap(p, p))
│       ├── err_fixed_runtime.yvpl         # Rejects fixed bindings depending on runtime state
│       ├── err_implicit_slicing.yvpl      # Rejects implicit object slicing
│       ├── err_plus_reassign.yvpl         # Rejects whole-object reassignment of Type+ params
│       ├── err_scalar_constraint.yvpl     # Rejects passing structural object to `scalar` param
│       ├── err_structural_constraint.yvpl # Rejects passing scalar to `structural` param
│       ├── err_none_not_scalar.yvpl       # Rejects passing `none` to `scalar` param
│       ├── err_take_reverts_to_parent.yvpl # Rejects accessing fields removed by static `take`
│       ├── err_self_outside_object.yvpl   # Rejects `self` outside object method context
│       ├── err_recursive_infinite_size.yvpl # Rejects unboxed infinite-size recursive objects
│       ├── err_slot_brace_scope.yvpl      # Rejects leaking locals out of `{ ... }` inside a slot
│       ├── err_for_in_inout_const.yvpl    # Rejects `for (inout x in constArr)`
│       ├── err_private_field_access.yvpl  # Rejects external access to `private:` fields (e.g. `String.len`)
│       ├── err_private_method_call.yvpl   # Rejects external calls to `private:` helper methods
│       ├── err_private_remove.yvpl        # Rejects removing `private:` fields via `-field`
│       └── err_protected_external.yvpl    # Rejects external access to `protected:` fields
└── vscode_ext/                            # VS Code syntax highlighting extension for .yvpl
    ├── package.json                       # Extension manifest
    ├── language-configuration.json        # Comments, brackets & indentation rules
    ├── README.md                          # Local installation instructions
    └── syntaxes/
        └── yvpl.tmLanguage.json           # TextMate syntax grammar
```

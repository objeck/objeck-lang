# Backlog

Known issues that do not block a release. Release blockers are silently wrong results, crashes, lost data, and
valid code newly refused with no easy way around it. Everything else is listed here and worked off as other work
goes on. Remove an entry in the change that fixes it.

## Compiler

| Issue | What a user sees | Workaround |
|---|---|---|
| **Severe. Decided: this becomes a compile error.** A `Dog[]` can be passed as an `Animal[]` and a `Cat` stored in it | The `Cat` is then used as a `Dog`: it runs `Dog` methods and its memory is read as a `Dog`'s, with no error | Copy into an `Animal[]` first |
| Types are identified by name in parts of the generics code | Look-alike names are refused (a class named like another class's type parameter) | Rename one |
| Two candidates from different type bounds, neither closer, are picked by bound order | The other method than expected may run | Write the argument's type with `->As(...)` |
| A lambda without a written type on a value with several bounds uses the first bound | A compile error for a method of another bound | Write the lambda's type |
| `b->As(T)->Pick(1)` on a class type parameter is refused | Compile error | Assign to a local of type `T` first |
| A lambda returning `T` in a class `G<T : Dog>` is refused with "Mismatch function return types" | Compile error | Return the bound type |
| A generic class cannot be a type bound | Compile error | Bound by a plain class or interface |
| `As(T)` for a method's own type parameter is not checked while the program runs | A wrong cast is found later than it should be | |
| `Pick<T : Named>(Int) ~ T` wins `Pick(1)<Cat>` over `Pick(Float) ~ Cell<Cat>` though `Cat` is not `Named` | Compile error | `Pick(1.0)<Cat>` |
| Named arguments stay ambiguous between overloads that differ only in the class of an array (`Dog[]`, `Cat[]`) | Compile error | Pass them by position |
| Probing a library parent's overloads leaks small records inside the compiler | Nothing visible | |
| A map literal's error for an indexed element names the array instead | Confusing message | |
| A written type such as `Pick(1)<Dog>` does not choose between overloads that return `Cell[]` | Compile error | Write the argument's exact type |
| A named call that fits no overload says it is ambiguous | Confusing message | |

## Characters and saved data

| Issue | What a user sees | Workaround |
|---|---|---|
| A `Char` literal past U+FFFF is refused on Windows | Compile error | Use a `String` |
| A `Char` array literal with such a character is one element longer on Windows | Size differs between platforms | Use a `String` |
| `Char[]` to `String` and back stops at the first zero with `String->New(Char[])` | Shorter `String` (documented) | `String->New(array, offset, length)` |
| Data saved by 2026.12.0 or earlier does not say which platform wrote it | Old Linux data with a character past U+FFFF reads one character short on Windows | Save it again |
| Bytes that are not UTF-8 convert differently per platform | Linux and macOS drop the stretch; Windows substitutes a character | Keep binary data in `Byte[]` |
| A `String` over half a surrogate pair, its other half in spare room, saved on Windows and read elsewhere | The `String` gains the whole character | None needed in practice |

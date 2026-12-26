[Index](../index.md) > [Language Reference](index.md) > Expressions

# Expressions

The following operators are supported.

Unary operators have the highest precedence:

* `New`, `First`, `Last`: Custom type operators
* `Before`, `After`: Object list operators
* `Handle`, `Object:Type`: Object handle operators
* `Int`, `Float`, `Str`: Type conversion operators
* `Abs`, `Sgn`: Numeric absolute value and sign operators
* `+`, `-`, `~`: Unary positive, negate and bitwise complement

Binary operators, from highest to lowest precedence:

* `^`: Arithmetic 'to-the-power-of'
* `*`, `/`, `Mod`: Arithmetic multiply, divide, remainder
* `Shl`, `Shr`, `Sar`: Bitwise shift operators
* `+`, `-`: Arithmetic add, subtract
* `<`, `>`, `<=`, `>=`, `=`, `<>`: Comparison operators
* `And`, `Or`, `Xor`: Bitwise And, Or and Exclusive Or

The logical `Not` operator is unary and binds looser than comparisons but tighter than `And`, `Or` and `Xor`. For example, `Not a = b` means `Not (a = b)`.

Unary operators take one operand, while binary operators take two.

Arithmetic operators require numeric operands. If both operands have the same numeric type, the result has that type. If one operand is an integer and the other is floating point, the integer is converted to floating point and the result is floating point. The `^` operator always produces a floating point result. Objects, pointers and `Null` cannot be used in arithmetic.

SteelBasic does not perform implicit conversions between strings and numbers:

* Strings and numbers cannot be compared or concatenated with each other.
* `+` concatenates strings only when both operands are strings.
* Comparing strings requires both operands to be strings; comparing numbers requires both operands to be numeric.
* Assignment, function arguments and return values are checked strictly. Integers widen to floating point automatically, but converting floating point to integer requires an explicit `Int()` conversion.

The `Int`, `Float` and `Str` operators convert values:

* `Int(value)` converts a numeric value to an integer, rounding to the nearest integer with ties rounded to even and clamping to the 32-bit integer range.
* `Float(value)` converts a numeric value to floating point.
* `Str(value)` converts an integer to a string. Use `StrF(value)` to convert a floating point value to a string.
* Use `Val(string)` and `ValF(string)` to convert strings to integers and floating point values. Conversion stops at the first non-numeric character in the string, or at the end of the string.

`Int`, `Float` and `Str` may be optionally followed by the appropriate type tag - ie: `Int%`, `Str$` and `Float#`.

Comparison operators always produce an integer result: 1 for true, 0 for false.

If one of the operands is a custom type object, the other must be an object of the same type, or `Null`, and the only comparisons allowed are `=` and `<>`. Built-in engine handles are plain integers, so they are compared as integer values; `Null` behaves as `0` when compared with an integer handle or assigned to an integer value.

The bitwise operators `And`, `Or`, `Xor`, `Shl`, `Shr` and `Sar` require integer operands and produce an integer result.

The `Not` operator returns `1` when its operand is false and `0` when it is true. When an expression is used as a condition - for example, in an `If` statement - integers and floating point values are true when non-zero, and strings are true when non-empty. Objects, pointers and `Null` cannot be used directly as conditions; compare them with `Null` using `=` or `<>`.

[Index](../index.md) > [Language Reference](index.md) > Variables

# Variables

Variables may be of any basic data type, or a custom type. A variable's type is determined by a special character that follows its identifier.

## Variable Types

These special characters are called 'type tags' and are:

* `%` For integer variables
* `#` For floating point variables
* `$` For string variables
* `:{typename}` For custom type variables

Here are some examples of valid variables:

```
Score%
Lives%
x_speed#
y_speed#
name$
title$
ali:Alien
player:Player
```

The type tag only needs to be added the first time you use a variable, after that you can leave the type tag off if you wish.

If you don't supply a type tag the first time a variable is used, the variable defaults to an integer.

It is illegal to use the same variable name with a different type. For example, if you already have an integer variable called `name%`, it is illegal to also have a string variable called `name$`.

A variable must be declared before it is read, either with `Local` or `Global`, or by assigning to it first. Declared variables start with a default value (`0`, `0.0`, `""`, or `Null` depending on their type). Reading an undeclared variable is a compilation error.

## Setting Variables

The `=` keyword is used to assign a value to a variable. For example, `score%=0` assigns the value `0` to the integer variable `score`.

## Variable Scope

Variables may also be either `global`, or `local`. This refers to where in a program a variable may be used.

- Global variables can be used from anywhere in the program.
- Local variables can only be used within the function they are created in.

The `Global` keyword is used to define one or more global variables. For example, `Global Score=0,Lives=3,Player_up=1` defines 3 global variables.

Similarly, `Local` is used to define local variables:

```
Local temp_x=x,temp_y=y
```

If you assign to a variable without defining it as either `Local` or `Global`, it defaults to being local.

## Arrays

Arrays are created using the standard BASIC `Dim` statement, and may be of any number of dimensions. For example:

```
Dim arr(10)
```

Creates a one dimensional array called `arr` with 11 elements numbered 0...10.

Arrays may be of any basic type, or a custom type.

The type of an array is specified using a type tag. For example:

```
Dim Deltas#(100)
```

Creates an array called `Deltas` of 101 floating point elements.

If the type tag is omitted, the array defaults to an integer array.

An array may be dimensioned at more than one point in a program, each time an array is dimensioned, it's previous contents are discarded. Arrays may be dimensioned inside functions, but a corresponding `Dim` statement of the same array must also appear somewhere in the main program. For example:

```
Dim test(0,0)

Function Setup( x,y )
  Dim test(x,y)
EndFunction
```

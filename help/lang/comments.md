[Index](../index.md) > [Language Reference](index.md) > Comments

# Comments

You add comments to your programs using the `'` character. Everything following the `'` until the end of the line will be ignored, this is useful for commenting your code - so you can always look through and follow each line in a logical manner.

The following code shows comments in use:

```
' Begin the Redraw Function
Function Redraw()
...
EndFunction
```

This code also shows a legal use of comments:

```
Function Redraw() ' Begin the Redraw Function
...
EndFunction
```

Multiline comments can be opened with `/*` and closed with `*/`. Multiline comments can be nested:

```
Function Foo()
  /*
  This is a comment
  /* Nested comment */
  This is another comment
  */
EndFunction
```

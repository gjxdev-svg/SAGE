# Scripting in SAGE: code and nodes are one script

A script is **one file**, `Scripts/GameScripts/Name.cs`. The **Scripting** panel shows it as C# (Code), as blocks (Nodes) or both (Split).
Edit either side and the other follows: nodes are not a second language, they are a view of the C#.

## What a node is

| In C# | As nodes |
|---|---|
| `void Update() { ... }` (also Start, FixedUpdate, Draw, End, `Hit(Entity other)`) | an **event** block; every method gets its own framed box (title bar = its signature; drag the title to move the whole method) |
| your own method | a **Function** block: name, inputs (parameters), output (return type) |
| a statement | a block with a white arrow on its left (in) and right (next): a method is one straight line from left to right. Drag a block next to a free arrow and it snaps in (Alt+drag takes it out) |
| `if / else if / else`, `for`, `foreach`, `while`, `do`, `switch` | blocks whose bodies hang in a lane to the lower right, and a **Next** arrow for what runs after |
| `return x;` `break;` `continue;` `throw ...;` | blocks that end a stack |
| `int a = ...;`  `a += 1;`  `a++;`  reading `a` | **Declare**, **Set** (= += -= *= /= %= ++ --), **Get** |
| `a + b`, `a < b`, `a && b`, `!a`, `-a`, `c ? a : b`, `(int)x`, `new Vector2(x, y)`, `target.Member` | round **value** nodes that plug into slots |
| `Heal(3)` / `int n = Add(2, 3)` | **Call Heal** / **Call Add** (a value) |
| the engine API (`Pressed("Space")`, `AddVelocity(y: 12)`, `Spawn(...)`, `obj.Teleport(x, y)` ...) | one node per `[Blueprint("Category")]` function, made from the C# source |
| anything else (try, lambda, `list.Add(x)`) | **Code** / **Expression** nodes holding your exact text |

## The four shapes of a function

```csharp
void Report()               // no inputs, no output
void Heal(int amount)       // inputs, no output
int  Seven()                // output, no inputs
int  Add(int a, int b)      // inputs and an output  (also:  float Boost(float v) => v * 2f;)
```
In the Function block's **Node** tab you set the name, the output type and the inputs; a function with an output needs
**Return** on every path (the Problems tab tells you when it does not).

## Rules that keep your code safe

* Only members that changed are rewritten. Inside a changed method, every statement you did not touch keeps its exact text,
  comments and blank lines. Usings, the class header, properties, constructors and nested types are never touched.
* Errors in the nodes (a function that does not return on every path, two functions with one name ...) stop the write: the file stays as it was.
* Node edits are saved a moment after the last change; code edits with Ctrl+S.
* Where blocks sit on the canvas is not code: `Scripts/GameScripts/Layout/<Name>.layout.json`. A method you changed in the code editor is arranged again.
* A new `[Blueprint("Category")]` function in `SageScriptCore/Api` shows up in the palette by itself.

# Calculator

`Calculator.c` defines the view and its arithmetic. The standalone
`main.c` owns one state instance and runs it directly with JUI. The grid
provides clearing, sign, backspace, decimal entry and four operations.
Use the mouse or Tab plus Space or Enter to activate a key.

Each key uses `jui_button` and gives the function it should call.
`calculator.jss` arranges the keypad, makes zero span two columns, and
colors the equals key. [Syntax guide](../../../../../docs/jui/syntax.md).

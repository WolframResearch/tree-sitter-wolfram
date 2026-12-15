   \!\(x\^2\)
(* ^ operator *)
(*   ^ string.box *)

   << Foo`Bar`
(* ^ operator *)
(*    ^ string.file *)

   =[weather in Paris]
(*   ^ string.freeform *)

(* The kernel rejects the long name of an operator where the operator is not valid *)
   f[\[Rule]]
(*   ^ character.named *)

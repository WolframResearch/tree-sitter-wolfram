   f[a_, {b_Integer, c_ : 0}] := a + b + c + d
(*   ^ symbol.pattern *)
(*                               ^ symbol.pattern *)
(*                                   ^ symbol.pattern *)
(*                                       ^ symbol.pattern *)
(*                                           ^ symbol *)

   g[a_][b_] = a b
(*             ^ symbol.pattern *)
(*               ^ symbol.pattern *)

   h[x_] /; x > 0 := x
(*          ^ symbol.pattern *)
(*                   ^ symbol.pattern *)

   x_ -> x
(*       ^ symbol.pattern *)

   p : {y_, _} :> p + y
(*                ^ symbol.pattern *)
(*                    ^ symbol.pattern *)

   k[x_] ^:= x
(*           ^ symbol.pattern *)

   k[x_] ^= x
(*          ^ symbol.pattern *)

   q[s__] := {s}
(*            ^ symbol.pattern *)

   x_ \[Rule] x
(*            ^ symbol.pattern *)

   x_ \[RuleDelayed] x
(*                   ^ symbol.pattern *)

(* A pattern name is local only inside its rule or definition *)
   Cases[e, z_]; z + x + a
(*          ^ symbol.pattern *)
(*               ^ symbol *)
(*                   ^ symbol *)
(*                       ^ symbol *)

(* The left side of a rule with no pattern does not open a scope *)
   m[<|"key" -> n_|>] := n
(*                       ^ symbol.pattern *)

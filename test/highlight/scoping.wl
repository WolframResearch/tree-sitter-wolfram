   Module[{x, y = b}, x + y + z + b]
(* ^ symbol *)
(*         ^ symbol.local *)
(*            ^ symbol.local *)
(*                ^ symbol *)
(*                    ^ symbol.local *)
(*                        ^ symbol.local *)
(*                            ^ symbol *)
(*                                ^ symbol *)

   DynamicModule[{u}, u]
(*                ^ symbol.local *)
(*                    ^ symbol.local *)

   With[{c = 1}, {d = c}, c + d]
(*       ^ symbol.local.constant *)
(*                ^ symbol.local.constant *)
(*                    ^ symbol.local.constant *)
(*                        ^ symbol.local.constant *)
(*                            ^ symbol.local.constant *)

   Block[{v}, v]
(*        ^ symbol.block *)
(*            ^ symbol.block *)

   Function[{s, t}, s + t]
(*           ^ symbol.parameter *)
(*              ^ symbol.parameter *)
(*                  ^ symbol.parameter *)
(*                      ^ symbol.parameter *)

   Function[q, q]
(*          ^ symbol.parameter *)
(*             ^ symbol.parameter *)

   Function[r + 1]
(*          ^ symbol *)

(* Function[Null, body, attributes] has no parameter *)
   Function[Null, Null + #, HoldAll]
(*          ^ symbol *)
(*                ^ symbol *)

   Function[{a, (* second *) d}, a + d, Listable]
(*           ^ symbol.parameter *)
(*                           ^ symbol.parameter *)
(*                               ^ symbol.parameter *)
(*                                   ^ symbol.parameter *)

   Block[{w = 1}, w]
(*        ^ symbol.block *)
(*                ^ symbol.block *)

   k |-> k + 1
(* ^ symbol.parameter *)
(*       ^ symbol.parameter *)

   {m, n} |-> m + n
(*  ^ symbol.parameter *)
(*     ^ symbol.parameter *)
(*            ^ symbol.parameter *)
(*                ^ symbol.parameter *)

   j \[Function] j
(* ^ symbol.parameter *)
(*               ^ symbol.parameter *)

(* A name is local only inside its construct *)
   x + y + c + v + s + q + k
(* ^ symbol *)
(*     ^ symbol *)
(*         ^ symbol *)
(*             ^ symbol *)
(*                 ^ symbol *)
(*                     ^ symbol *)
(*                         ^ symbol *)

(* A comment among the variables *)
   Module[{e, (* count *) g}, e + g]
(*         ^ symbol.local *)
(*                        ^ symbol.local *)
(*                            ^ symbol.local *)
(*                                ^ symbol.local *)

(* The inner construct wins *)
   Module[{h}, Block[{h}, h]; h]
(*         ^ symbol.local *)
(*                    ^ symbol.block *)
(*                        ^ symbol.block *)
(*                            ^ symbol.local *)

(* A list that is the body of With holds no variables *)
   With[{i = 1}, {o = i}]
(*       ^ symbol.local.constant *)
(*                ^ symbol *)
(*                    ^ symbol.local.constant *)

(* Only = and := give a variable a value *)
   Module[{l -> 1}, l]
(*         ^ symbol *)
(*                  ^ symbol *)

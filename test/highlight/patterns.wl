   f[x_, y__Integer, z___, w_.]
(* ^ symbol *)
(*   ^ symbol.pattern *)
(*    ^ blank *)
(*       ^ symbol.pattern *)
(*        ^ blank *)
(*          ^ symbol *)
(*                   ^ symbol.pattern *)
(*                    ^ blank *)
(*                         ^ symbol.pattern *)
(*                          ^ blank *)

   p : _List
(* ^ symbol.pattern *)
(*   ^ punctuation.delimiter *)
(*     ^ blank *)
(*      ^ symbol *)

   #1 + ## + #name &
(* ^ slot *)
(*      ^ slot *)
(*           ^ slot *)
(*                 ^ operator *)

   %% + %3
(* ^ out *)
(*      ^ out *)

   f::usage
(* ^ symbol *)
(*  ^ operator *)
(*    ^ message.tag *)

(* Only the name in the pattern is a pattern name *)
   f[x_] := x + y
(*   ^ symbol.pattern *)
(*          ^ symbol *)
(*              ^ symbol *)

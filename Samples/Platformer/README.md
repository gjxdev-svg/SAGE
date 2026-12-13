# Platformer sample (all C#)

File > Open Project... and pick this folder, then press Play. No C++: the level is built by `Scripts/LevelBuilder.cs`
from `Assets/Maps/world1.txt` (edit it, save, press R in the game). Tuning lives in the data asset `Assets/Config/Game.asset`.

| File | Shows |
|---|---|
| Game.cs | script fields, data assets, camera, HUD (DrawText), input Bind, SetGravity, Follow, SetActive, DestroyAfter, Rumble |
| Player.cs | Velocity/OnGround, Hit(), squash with SetSize, Flip, input actions |
| Patroller.cs | physics from code (AddPhysics/AddCollider), enemy data asset |
| Lift.cs | kinematic body |
| Pulser.cs | SetEnabled on one component |
| Coin.cs, Effects.cs | Position/SetSize, Mover + Lifetime sparks |

#pragma once

#include <Frigga/Macro.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Physics/Physics.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

/// Runs in the Simulation pipeline (fixed rate, Play only). Each tick it builds a MoveCommand per
/// CharacterControllerComponent and hands it to Physics::SimulateCommand. Gated on IsRunning, so
/// Pause and game pause freeze it, like the physics step.
class CharacterMovementSystem: public fr::System
{
  public:
    CharacterMovementSystem(const skr::Arc<fr::Registry> &registry, const skr::Arc<fg::Input> &input,
                            const skr::Arc<fg::Physics> &physics,
                            const skr::Arc<fg::SceneSimulationState> &simulation);

    void PreUpdate(float deltaTime) override;

  private:
    skr::Arc<fg::Input> mInput;
    skr::Arc<fg::Physics> mPhysics;
    skr::Arc<fg::SceneSimulationState> mSimulation;
};

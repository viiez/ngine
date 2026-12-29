module ngine.physics;

import ngine.core;
import ngine.reflect;
import ngine.world;
import ngine.terrain;

namespace ngine::physics {

void register_types(reflect::TypeRegistry& types) {
    terrain::register_types(types);
    if (types.find<MotionType>() == nullptr) {
        types.add<MotionType>("MotionType")
            .value("Static", MotionType::Static)
            .value("Kinematic", MotionType::Kinematic)
            .value("Dynamic", MotionType::Dynamic);
    }
    if (types.find<PhysicsLayer>() == nullptr) {
        types.add<PhysicsLayer>("PhysicsLayer")
            .value("Static", PhysicsLayer::Static)
            .value("Moving", PhysicsLayer::Moving)
            .value("Character", PhysicsLayer::Character)
            .value("Debris", PhysicsLayer::Debris)
            .value("Sensor", PhysicsLayer::Sensor);
    }
    if (types.find<ShapeType>() == nullptr) {
        types.add<ShapeType>("ShapeType")
            .value("Sphere", ShapeType::Sphere)
            .value("Box", ShapeType::Box)
            .value("Capsule", ShapeType::Capsule)
            .value("ConvexHull", ShapeType::ConvexHull)
            .value("Mesh", ShapeType::Mesh);
    }
    if (types.find<RigidBody>() == nullptr) {
        // Clients brauchen Art und Ebene für ihre kinematischen Stellvertreter (R5.3); den Rest
        // rechnet nur der Server.
        types.add<RigidBody>("RigidBody")
            .replicated()
            .field("motion", &RigidBody::motion)
            .field("layer", &RigidBody::layer)
            .field("mass", &RigidBody::mass)
            .range(0.0, 100000.0)
            .local()
            .field("friction", &RigidBody::friction)
            .range(0.0, 2.0, 0.01)
            .local()
            .field("restitution", &RigidBody::restitution)
            .range(0.0, 1.0, 0.01)
            .local()
            .field("linear_damping", &RigidBody::linear_damping)
            .range(0.0, 10.0, 0.01)
            .local()
            .field("angular_damping", &RigidBody::angular_damping)
            .range(0.0, 10.0, 0.01)
            .local()
            .field("gravity_factor", &RigidBody::gravity_factor)
            .local()
            .field("allow_sleep", &RigidBody::allow_sleep)
            .local()
            .field("linear_velocity", &RigidBody::linear_velocity)
            .local()
            .field("angular_velocity", &RigidBody::angular_velocity)
            .local();
    }
    if (types.find<Collider>() == nullptr) {
        // Kollision der Vorhersage auf Clients (R5.3).
        types.add<Collider>("Collider")
            .replicated()
            .field("shape", &Collider::shape)
            .field("radius", &Collider::radius)
            .range(0.001, 1000.0, 0.01)
            .field("half_extents", &Collider::half_extents)
            .field("half_height", &Collider::half_height)
            .range(0.0, 1000.0, 0.01)
            .field("offset", &Collider::offset)
            .field("model", &Collider::model)
            .hint(reflect::Hint::Asset)
            .field("mesh", &Collider::mesh)
            .field("sensor", &Collider::sensor);
    }
    if (types.find<CharacterController>() == nullptr) {
        // Die eigene Figur rechnet der Client mit denselben Werten voraus (R5.3).
        types.add<CharacterController>("CharacterController")
            .replicated()
            .field("radius", &CharacterController::radius)
            .range(0.05, 5.0, 0.01)
            .field("height", &CharacterController::height)
            .range(0.2, 10.0, 0.01)
            .field("crouch_height", &CharacterController::crouch_height)
            .range(0.2, 10.0, 0.01)
            .field("max_slope", &CharacterController::max_slope)
            .hint(reflect::Hint::Angle)
            .range(0.0, 1.5)
            .field("step_height", &CharacterController::step_height)
            .range(0.0, 2.0, 0.01)
            .field("jump_height", &CharacterController::jump_height)
            .range(0.0, 20.0, 0.01)
            .field("walk_speed", &CharacterController::walk_speed)
            .range(0.0, 100.0, 0.1)
            .field("run_speed", &CharacterController::run_speed)
            .range(0.0, 100.0, 0.1)
            .field("crouch_speed", &CharacterController::crouch_speed)
            .range(0.0, 100.0, 0.1)
            .field("ground_acceleration", &CharacterController::ground_acceleration)
            .range(0.0, 1000.0, 0.5)
            .field("air_acceleration", &CharacterController::air_acceleration)
            .range(0.0, 1000.0, 0.5)
            .field("gravity_factor", &CharacterController::gravity_factor)
            .field("mass", &CharacterController::mass)
            .range(0.0, 100000.0)
            .field("push_strength", &CharacterController::push_strength)
            .range(0.0, 100000.0)
            .field("step_length", &CharacterController::step_length)
            .range(0.05, 10.0, 0.01);
    }
    if (types.find<GroundState>() == nullptr) {
        types.add<GroundState>("GroundState")
            .value("Air", GroundState::Air)
            .value("Ground", GroundState::Ground)
            .value("Steep", GroundState::Steep);
    }
    if (types.find<CharacterMotion>() == nullptr) {
        types.add<CharacterMotion>("CharacterMotion")
            .transient()
            // Clients sehen, wie sich fremde Figuren bewegen (R5.2); die Wünsche bleiben lokal.
            .replicated()
            .field("move", &CharacterMotion::move)
            .local()
            .field("run", &CharacterMotion::run)
            .local()
            .field("crouch", &CharacterMotion::crouch)
            .local()
            .field("jump", &CharacterMotion::jump)
            .local()
            .field("velocity", &CharacterMotion::velocity)
            .field("ground", &CharacterMotion::ground)
            .field("ground_normal", &CharacterMotion::ground_normal)
            .local()
            .field("ground_entity", &CharacterMotion::ground_entity)
            .hint(reflect::Hint::Entity)
            .local()
            // Schritte fremder Figuren klingen auf Clients nach ihrem Boden (R5.5).
            .field("ground_material", &CharacterMotion::ground_material)
            .field("crouched", &CharacterMotion::crouched);
    }
    // Zuletzt, damit die Reihenfolge der übrigen Typen bleibt (R5.3).
    if (types.find<Predicted>() == nullptr) {
        types.add<Predicted>("Predicted").transient();
    }
}

} // namespace ngine::physics

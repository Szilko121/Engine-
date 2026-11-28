using SzEngine;
public class Spin : MonoBehaviour {
    public override void Update(float deltaTime) { transform.localEulerAngles.y += 45 * deltaTime; }
}

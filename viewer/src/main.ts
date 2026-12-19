import { OpxViewerApp } from "./app";
import "./styles.css";

const root = document.querySelector<HTMLElement>("#app");
if (!root) {
  throw new Error("Missing #app root element.");
}

const app = new OpxViewerApp(root);
void app.start();

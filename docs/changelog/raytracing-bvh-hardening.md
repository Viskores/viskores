## Harden ray-tracing BVH construction and traversal

Ray-tracing BVH construction now validates bounding boxes and safely handles empty and single-box inputs without modifying caller data. BVHs track their construction state and are invalidated when their input data changes. Traversal handles unconstructed and empty trees, and stops safely if its fixed-size stack is exhausted. Stack exhaustion can cause a hit to be missed or a farther hit to be returned. Regression tests cover these cases.

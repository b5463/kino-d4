CREATE INDEX "captures_trash_deleted_at" ON "captures" USING btree ("deleted_at") WHERE "captures"."deleted_at" is not null;--> statement-breakpoint
CREATE INDEX "processing_events_failures" ON "processing_events" USING btree ("status") WHERE "processing_events"."status" in ('failed', 'abandoned');--> statement-breakpoint
CREATE INDEX "upload_sessions_asset" ON "upload_sessions" USING btree ("asset_id");--> statement-breakpoint
CREATE INDEX "upload_sessions_status_created" ON "upload_sessions" USING btree ("status","created_at");
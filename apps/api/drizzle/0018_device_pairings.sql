CREATE TABLE "device_pairings" (
	"id" text PRIMARY KEY NOT NULL,
	"serial" text NOT NULL,
	"product" text NOT NULL,
	"hardware_revision" text NOT NULL,
	"name" text,
	"code" text NOT NULL,
	"poll_token_hash" text NOT NULL,
	"approved_at" timestamp with time zone,
	"claimed_at" timestamp with time zone,
	"device_id" text,
	"expires_at" timestamp with time zone NOT NULL,
	"created_at" timestamp with time zone DEFAULT now() NOT NULL
);
--> statement-breakpoint
CREATE UNIQUE INDEX "device_pairings_code_unique" ON "device_pairings" USING btree ("code");